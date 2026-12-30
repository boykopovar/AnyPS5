import contextlib
import copy
import hashlib
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import tracemalloc
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import frame_replay_report as report
import frame_replay_sweep as sweep


COMMIT = "a" * 40
ARM = {"commit": COMMIT, "replay": "replay", "inspect": "inspect", "library_dirs": ["."]}
NATIVE = {
    "frames": 3, "replay_s": 0.1, "fps": 30.0,
    "frame_ms": {"p50": 20.5, "p90": 21.0, "max": 21.0, "each": [20, 21]},
    "passes": [{"replay_s": 0.1, "frames": 3, "p50": 20.5, "pace_timeouts": 0, "synthesized": 0}],
    "kept_reservations": 0, "submits": 4, "delta_mib": 1.0, "park_restores": 0,
    "pace_timeouts": 0, "pace_wait_s": 0.0, "stale_registrations": 0,
    "failed_registrations": 0, "skipped_mib": 0.0, "threads": 1,
    "released_waits": 0, "of_them_from_earlier_writes": 0, "of_them_synthesized": 0,
    "unfinished": 0, "frames_compared": 1, "pixels_identical": 1.0,
    "max_channel_diff": 0, "load_s": 0.01, "journal_s": 0.02,
}
HOST = """AnyPS5 host report (format 1)
commit: aaaaaaaaaaaa
[system]
os: Test OS
cpu: Test CPU
cpu_threads: 8
memory_mib: 16384
cpu_gate: passed
[sdl]
linked: 2.30.0
compiled: 2.30.0
[gpu]
device: Test GPU
type: discrete
vendor_id: 0x1234
device_id: 0x5678
vulkan_api: 1.4.335
driver: Test Driver
driver_info: Test 1.0
driver_version: 1.0.0
driver_version_raw: 0x12345678
subgroup_size: 32
device_local_mib: 8192
candidates: Test GPU
present_modes: unknown
present_mode_requested: default
[vulkan]
shaderInt64: feature required present
[shader_cache]
state: present
size_mib: 1
[environment]
ANYPS5_HOST_REPORT: 1
"""


def warm_native():
    native = copy.deepcopy(NATIVE)
    native["frames"] = 12
    native["frame_ms"] = {"p50": 20.0, "p90": 25.0, "max": 25.0, "each": [20] * 3 + [15] * 3 + [25] * 3}
    native["passes"] = [
        {"replay_s": 1.0, "frames": 4, "p50": 250.0, "pace_timeouts": 0, "synthesized": 0, "draws": 400,
         "dispatches": 80, "gpu_busy_ms": 100.0, "timed_batches": 8, "draw_packet_ms": 400.0, "dispatch_packet_ms": 40.0},
        {"replay_s": 0.08, "frames": 4, "p50": 20.0, "pace_timeouts": 0, "synthesized": 0, "draws": 400,
         "dispatches": 80, "gpu_busy_ms": 40.0, "timed_batches": 8, "draw_packet_ms": 20.0, "dispatch_packet_ms": 4.0},
        {"replay_s": 0.06, "frames": 4, "p50": 15.0, "pace_timeouts": 0, "synthesized": 0, "draws": 400,
         "dispatches": 80, "gpu_busy_ms": 36.0, "timed_batches": 8, "draw_packet_ms": 12.0, "dispatch_packet_ms": 2.0},
        {"replay_s": 0.1, "frames": 4, "p50": 25.0, "pace_timeouts": 0, "synthesized": 0, "draws": 400,
         "dispatches": 80, "gpu_busy_ms": 44.0, "timed_batches": 8, "draw_packet_ms": 16.0, "dispatch_packet_ms": 3.2},
    ]
    return native


class WarmPassSummaryTests(unittest.TestCase):
    def test_summary_is_the_median_of_the_passes_after_the_first(self):
        summary = report.warm_pass_summary(warm_native())
        self.assertEqual(summary["passes"], 4)
        self.assertEqual(summary["warm_passes"], 3)
        self.assertTrue(summary["first_pass_excluded"])
        self.assertAlmostEqual(summary["ms_per_frame"], 20.0)
        self.assertAlmostEqual(summary["gpu_ms_per_frame"], 10.0)
        self.assertAlmostEqual(summary["us_per_draw"], 40.0)
        self.assertAlmostEqual(summary["us_per_dispatch"], 40.0)
        self.assertEqual(summary["draws_per_frame"], 100.0)
        self.assertEqual(summary["dispatches_per_frame"], 20.0)
        self.assertEqual(report.warm_pass_summary_line(warm_native()),
                         "passes 2-4 median: 20.000 ms per frame, GPU 10.000 ms per frame, "
                         "40.00 us per draw (100.0 per frame), 40.00 us per dispatch (20.0 per frame)")

    def test_missing_gpu_time_and_draw_profile_are_unavailable(self):
        native = warm_native()
        for entry in native["passes"]:
            entry["gpu_busy_ms"] = None
            del entry["draw_packet_ms"]
        native["passes"][2]["dispatches"] = 0
        summary = report.warm_pass_summary(native)
        self.assertAlmostEqual(summary["ms_per_frame"], 20.0)
        for key in ("gpu_ms_per_frame", "us_per_draw", "us_per_dispatch"):
            self.assertIsNone(summary[key], key)
        self.assertEqual(report.warm_pass_summary_line(native),
                         "passes 2-4 median: 20.000 ms per frame, GPU unavailable ms per frame, "
                         "unavailable us per draw (100.0 per frame), unavailable us per dispatch (20.0 per frame)")

    def test_a_single_pass_is_summarized_whole(self):
        summary = report.warm_pass_summary(NATIVE)
        self.assertEqual((summary["warm_passes"], summary["first_pass_excluded"]), (1, False))
        self.assertAlmostEqual(summary["ms_per_frame"], 100.0 / 3)
        self.assertTrue(report.warm_pass_summary_line(NATIVE).startswith("passes 1-1 median: 33.333 ms per frame"))
        self.assertIsNone(report.comparison_metric(NATIVE, "warm_ms_per_frame"))
        self.assertAlmostEqual(report.comparison_metric(warm_native(), "warm_ms_per_frame"), 20.0)

    def test_repeat_sets_the_expected_pass_count(self):
        stdout = json.dumps(warm_native())
        self.assertIn("native replay used multiple passes instead of a fresh process with repeat 1",
                      report.parse_replay_result(stdout, HOST)["issues"])
        self.assertEqual(report.parse_replay_result(stdout, HOST, repeat=4)["issues"], [])
        self.assertIn("native replay completed 4 of 5 requested passes",
                      report.parse_replay_result(stdout, HOST, repeat=5)["issues"])

    def test_repeated_pass_frame_counts_must_match_measured_passes(self):
        native = warm_native()
        native["passes"][1]["frames"] = 0
        native["passes"][2]["frames"] = 1
        native["frames"] = 5
        native["frame_ms"]["each"] = [25] * 3
        self.assertEqual(report.parse_replay_result(json.dumps(native), HOST, repeat=4)["issues"], [])
        for frames, intervals in ((6, 3), (5, 4)):
            with self.subTest(frames=frames, intervals=intervals):
                native["frames"] = frames
                native["frame_ms"]["each"] = [25] * intervals
                assessment = report.parse_replay_result(json.dumps(native), HOST, repeat=4)
                self.assertIn("native replay result: native replay pass/frame counts disagree", assessment["issues"])
                self.assertIsNone(assessment["native"])

    def test_one_ready_frame_per_pass_has_no_frame_percentiles(self):
        native = warm_native()
        for entry in native["passes"]:
            entry["frames"] = 1
        native["frames"] = 3
        native["frame_ms"] = {"p50": 0, "p90": 0, "max": 0, "each": []}
        assessment = report.parse_replay_result(json.dumps(native), HOST, repeat=4)
        self.assertIsNotNone(assessment["native"])
        self.assertTrue(any("fewer than two ready frames" in issue for issue in assessment["issues"]))
        self.assertIsNone(report.comparison_metric(native, "p50_ms"))
        native = warm_native()
        assessment = report.parse_replay_result(json.dumps(native), HOST, repeat=4)
        self.assertEqual(assessment["issues"], [])
        self.assertEqual(report.comparison_metric(native, "p50_ms"), native["frame_ms"]["p50"])

    def test_command_line_reads_bom_encoded_saved_stdout(self):
        with tempfile.TemporaryDirectory() as directory:
            result = Path(directory) / "replay.json"
            expected = report.warm_pass_summary(warm_native())
            stdout = json.dumps(warm_native()) + "\n"
            for encoding in ("utf-8-sig", "utf-16"):
                with self.subTest(encoding=encoding):
                    result.write_bytes(stdout.encode(encoding))
                    output = io.StringIO()
                    with contextlib.redirect_stdout(output):
                        self.assertEqual(report.main([str(result), "--json"]), 0)
                    self.assertEqual(json.loads(output.getvalue()), expected)

    def test_command_line_prints_the_summary_of_a_saved_result(self):
        with tempfile.TemporaryDirectory() as directory:
            result = Path(directory) / "replay.json"
            result.write_text("[frame-replay] log line\n" + json.dumps(warm_native()) + "\n", encoding="utf-8")
            output = io.StringIO()
            with contextlib.redirect_stdout(output):
                self.assertEqual(report.main([str(result)]), 0)
            self.assertEqual(output.getvalue(), report.warm_pass_summary_line(warm_native()) + "\n")
            output = io.StringIO()
            with contextlib.redirect_stdout(output):
                self.assertEqual(report.main([str(result), "--json"]), 0)
            self.assertEqual(json.loads(output.getvalue())["us_per_draw"], 40.0)
            result.write_text("{}", encoding="utf-8")
            errors = io.StringIO()
            with contextlib.redirect_stderr(errors):
                self.assertEqual(report.main([str(result)]), 2)
            self.assertIn("native replay result has no passes", errors.getvalue())


def comparison_trial(arm, iteration, **metrics):
    host = {"system": {"os": "Test OS", "cpu": "Test CPU"}, "gpu": {"device": "Test GPU", "driver": "Test Driver"}}
    return {"arm": arm, "iteration": iteration, "phase": "trial", "returncode": 0, "timed_out": False, "log_limit": False,
            "assessment": {"native": metrics, "host": host, "issues": [], "unknowns": []}}


def comparison_report(*runs, markdown=False):
    return report.replay_comparison_report(
        {"format": "aps5-frame-replay-comparison/1", "complete": True, "runs": list(runs)}, markdown=markdown)


class ReplayComparisonReportTests(unittest.TestCase):
    def test_balanced_changes_have_zero_median(self):
        result = comparison_report(comparison_trial("baseline", 1, fps=30), comparison_trial("candidate", 1, fps=33),
                                   comparison_trial("baseline", 2, fps=30), comparison_trial("candidate", 2, fps=27))
        self.assertEqual(result["paired_observations"]["fps"],
                         {"n": 2, "median_change_pct": 0, "min_change_pct": -10, "max_change_pct": 10})

    def test_median_uses_the_recorded_decimal_values(self):
        result = comparison_report(comparison_trial("baseline", 1, replay_s=0.1), comparison_trial("baseline", 2, replay_s=0.2))
        self.assertEqual(result["observations"]["baseline"]["metrics"]["replay_s"]["median"], 0.15)

    def test_percentage_near_equal_measurements(self):
        result = comparison_report(comparison_trial("baseline", 1, replay_s=1000.001),
                                   comparison_trial("candidate", 1, replay_s=1000.002))
        timing = result["pairs"][0]["metrics"]["replay_s"]
        self.assertEqual(timing["change"], 0.001)
        self.assertEqual(timing["change_pct"], 100 / 1000001)

    def test_nearby_measurements_keep_their_range(self):
        text = comparison_report(comparison_trial("baseline", 1, replay_s=1000.001),
                                 comparison_trial("baseline", 2, replay_s=1000.002), markdown=True)
        self.assertIn("1000.0015 [1000.001, 1000.002]", text)

    def test_nonzero_candidate_does_not_show_a_complete_drop(self):
        text = comparison_report(comparison_trial("baseline", 1, fps=4000),
                                 comparison_trial("candidate", 1, fps=1),
                                 comparison_trial("baseline", 2, fps=1e15),
                                 comparison_trial("candidate", 2, fps=0.001), markdown=True)
        self.assertIn("| -99.975% |", text)
        self.assertIn("| ≈-100% |", text)

    def test_partial_metrics_show_their_sample_size(self):
        ready = {"p50": 0, "each": [0, 0]}
        first = comparison_trial("baseline", 1, replay_s=0.1, frame_ms=ready)
        second = comparison_trial("baseline", 2, replay_s=0.2, frame_ms={"each": []})
        text = comparison_report(first, second, markdown=True)
        self.assertIn("| baseline | 2 / 2 | 0.15 [0.1, 0.2] | unavailable | 0 [0, 0] (n=1) |", text)
        both = comparison_report(first, comparison_trial("baseline", 2, replay_s=0.2, frame_ms=ready), markdown=True)
        self.assertNotIn("(n=1)", both)

    def test_run_outcomes_identify_the_affected_iterations(self):
        timeout = {**comparison_trial("candidate", 8), "returncode": None, "timed_out": True}
        limited = {**comparison_trial("candidate", 3), "returncode": 0, "log_limit": True}
        missing = {**comparison_trial("baseline", 3), "returncode": None}
        text = comparison_report(timeout, limited, missing, markdown=True)
        self.assertIn("| Run | Arm | Phase | Iteration | Exit | Evidence issues |", text)
        self.assertIn("| 1 | candidate | trial | 8 | unavailable (timeout) |", text)
        self.assertIn("| 2 | candidate | trial | 3 | 0 (log limit) |", text)
        self.assertIn("| 3 | baseline | trial | 3 | unavailable |", text)

    def test_diagnostics_keep_literal_markdown_characters(self):
        run = comparison_trial("baseline", 1)
        run["assessment"]["issues"] = [r"Run \| *missing* _frames_"]
        run["assessment"]["unknowns"] = ["[trial](7) ~~slow~~", "2. Missing frame", "# Trial"]
        text = comparison_report(run, markdown=True)
        self.assertIn(r"| Run \\\| \*missing\* \_frames\_ |", text)
        self.assertIn(r"- \[trial\](7) \~\~slow\~\~ (runs: baseline trial 1)", text)
        self.assertIn(r"- 2\. Missing frame (runs: baseline trial 1)", text)
        self.assertIn(r"- \# Trial (runs: baseline trial 1)", text)


class FrameReplayReportTests(unittest.TestCase):
    def test_bad_saved_metrics_do_not_break_other_observations(self):
        assessment = report.parse_replay_result(json.dumps(NATIVE), HOST)
        trial = {"phase": "trial", "iteration": 1, "returncode": 0, "timed_out": False, "log_limit": False}
        for key, value, metric in (("frame_ms", [], "p50_ms"), ("fps", 10**309, "fps"),
                                   ("replay_s", 1e308, "replay_s")):
            with self.subTest(key=key):
                candidate = copy.deepcopy(assessment)
                candidate["native"][key] = value
                payload = {"format": "aps5-frame-replay-comparison/1", "complete": True,
                           "runs": [{**trial, "arm": "baseline", "assessment": assessment},
                                    {**trial, "arm": "candidate", "assessment": candidate}]}
                result = report.replay_comparison_report(payload)
                metrics = result["observations"]["candidate"]["metrics"]
                self.assertIsNone(metrics[metric]["median"])
                self.assertEqual(metrics["replay_s" if metric == "fps" else "fps"]["n"], 1)
                self.assertIsNone(result["pairs"][0]["metrics"][metric]["candidate"])
                self.assertIsNone(result["paired_observations"][metric]["median_change_pct"])

    def test_zero_millisecond_frames_count_in_observations_but_not_percentages(self):
        runs = []
        for iteration, p50 in ((1, 0), (2, 0), (3, 1)):
            native = copy.deepcopy(NATIVE)
            native["frame_ms"] = {"p50": p50, "p90": p50, "max": p50, "each": [p50, p50]}
            assessment = report.parse_replay_result(json.dumps(native), HOST)
            self.assertEqual(assessment["issues"], [])
            runs += [{"phase": "trial", "iteration": iteration, "returncode": 0, "timed_out": False,
                      "log_limit": False, "arm": arm, "assessment": copy.deepcopy(assessment)}
                     for arm in ("baseline", "candidate")]
        result = report.replay_comparison_report(
            {"format": "aps5-frame-replay-comparison/1", "complete": True, "runs": runs})
        for arm in ("baseline", "candidate"):
            self.assertEqual(result["observations"][arm]["metrics"]["p50_ms"], {"n": 3, "median": 0, "min": 0, "max": 1})
        self.assertEqual(result["pairs"][0]["metrics"]["p50_ms"], {"baseline": 0, "candidate": 0, "change": 0, "change_pct": None})
        self.assertEqual(result["pairs"][2]["metrics"]["p50_ms"]["change_pct"], 0)
        self.assertEqual(result["paired_observations"]["p50_ms"]["n"], 1)

    def test_saved_comparison_refuses_a_non_object_inputs_section(self):
        with self.assertRaisesRegex(ValueError, "comparison inputs must be an object"):
            report.replay_comparison_report({"format": "aps5-frame-replay-comparison/1", "runs": [], "inputs": []})

    def test_large_finite_percentage_changes_keep_a_finite_median(self):
        baseline = report.parse_replay_result(json.dumps(NATIVE), HOST)
        candidate = copy.deepcopy(baseline)
        baseline["native"]["fps"] = 1e-306
        candidate["native"]["fps"] = 1.0
        runs = [{"phase": "trial", "iteration": iteration, "returncode": 0, "timed_out": False,
                 "log_limit": False, "arm": arm, "assessment": assessment}
                for iteration in (1, 2)
                for arm, assessment in (("baseline", baseline), ("candidate", candidate))]
        result = report.replay_comparison_report(
            {"format": "aps5-frame-replay-comparison/1", "complete": True, "runs": runs})
        fps = result["paired_observations"]["fps"]
        self.assertEqual(fps["n"], 2)
        self.assertEqual(fps["median_change_pct"], fps["max_change_pct"])

    def test_host_report_preserves_unicode_separators_inside_values(self):
        for separator in ("\x85", "\u2028", "\u2029"):
            for newline in ("\n", "\r\n"):
                with self.subTest(separator=separator, newline=newline):
                    driver = f"Test{separator}Driver"
                    environment = f"capture{separator}folder"
                    raw = HOST.replace("Test 1.0", driver)
                    raw += f"APS5_TRACE_DIR: {environment}\nVK_LOADER_DEBUG: info\n"
                    raw = raw.replace("\n", newline)
                    parsed = report.parse_replay_host_report(raw + "warning: loading frames" + newline, COMMIT)
                    self.assertEqual(parsed["gpu"]["driver_info"], driver)
                    self.assertEqual(parsed["environment"]["APS5_TRACE_DIR"], environment)
                    self.assertEqual(parsed["environment"]["VK_LOADER_DEBUG"], "info")
                    self.assertEqual(parsed["raw"], raw)

    def test_exact_skipped_page_disqualifies_an_otherwise_healthy_run(self):
        for native, skipped in (
            (NATIVE, False),
            ({**NATIVE, "skipped_bytes": 0}, False),
            ({**NATIVE, "skipped_bytes": 4096}, True),
            ({**NATIVE, "skipped_mib": 0.1}, True),
        ):
            with self.subTest(skipped_bytes=native.get("skipped_bytes"), skipped_mib=native["skipped_mib"]):
                assessment = report.parse_replay_result(json.dumps(native), HOST, COMMIT)
                self.assertEqual(assessment["native"], native)
                expected = ["native replay skipped memory ranges"] if skipped else []
                self.assertEqual(assessment["issues"], expected)

    def test_saved_assessment_cannot_count_a_skipped_page_as_healthy(self):
        baseline = report.parse_replay_result(json.dumps(NATIVE), HOST, COMMIT)
        candidate = copy.deepcopy(baseline)
        candidate["native"]["skipped_bytes"] = 4096
        trial = {"phase": "trial", "iteration": 1, "returncode": 0, "timed_out": False, "log_limit": False}
        payload = {"format": "aps5-frame-replay-comparison/1", "complete": True,
                   "runs": [{**trial, "arm": "baseline", "assessment": baseline},
                            {**trial, "arm": "candidate", "assessment": candidate}]}
        result = report.replay_comparison_report(payload)
        self.assertEqual(result["observations"]["baseline"]["healthy_trials"], 1)
        self.assertEqual(result["observations"]["candidate"]["healthy_trials"], 0)
        self.assertEqual(result["runs"][1]["assessment"]["issues"], ["native replay skipped memory ranges"])
        self.assertEqual(candidate["issues"], [])

    def test_invalid_exact_skip_count_fails_native_result_validation(self):
        for skipped_bytes in (-1, 0.0, False, None, 1 << 64):
            with self.subTest(skipped_bytes=skipped_bytes):
                native = {**NATIVE, "skipped_bytes": skipped_bytes}
                assessment = report.parse_replay_result(json.dumps(native), HOST, COMMIT)
                self.assertIsNone(assessment["native"])
                self.assertIn("native replay result: native replay skipped_bytes must be a nonnegative integer",
                              assessment["issues"])

    def test_native_unavailable_reasons_belong_to_the_host_report(self):
        reasons = ["cpu: cpuid", "memory: no source", "os: uname failed"]
        raw = HOST + "[unavailable]\n" + "\n".join(reasons) + "\n"
        parsed = report.parse_replay_host_report(raw + "warning: loading frames\n", COMMIT)
        self.assertEqual(parsed["unavailable"], reasons)
        self.assertEqual(parsed["raw"], raw)
        with self.assertRaisesRegex(ValueError, "contradictory invocation host reports"):
            report.parse_replay_host_report(raw + raw.replace("os: uname failed", "os: no source"), COMMIT)

    def test_a_largest_log_is_parsed_without_holding_its_lines(self):
        filler = "validation layer output\n"
        text = HOST + filler * ((report.MAX_LOG_BYTES - len(HOST)) // len(filler))
        tracemalloc.start()
        try:
            parsed = report.parse_replay_host_report(text, COMMIT)
            peak = tracemalloc.get_traced_memory()[1]
        finally:
            tracemalloc.stop()
        self.assertEqual(parsed["raw"], HOST)
        self.assertLess(peak, 2 * report.MAX_LOG_BYTES)

    def test_validation_diagnostics_in_stdout_and_stderr(self):
        for stdout_bytes in (False, True):
            for stderr_bytes in (False, True):
                stdout = json.dumps(NATIVE)
                stderr = HOST
                healthy = report.parse_replay_result(stdout.encode() if stdout_bytes else stdout,
                                                     stderr.encode() if stderr_bytes else stderr, COMMIT)
                self.assertEqual(len(healthy["issues"]), 1 if stderr_bytes else 0)
                if stderr_bytes:
                    self.assertIsNone(healthy["host"])
                for stream in ("stdout", "stderr", "both"):
                    for diagnostic in ("Validation Error: shader interface exceeds the device limit",
                                       "VUID-RuntimeSpirv-Location-06272",
                                       "SYNC-HAZARD-WRITE-AFTER-WRITE(ERROR / SPEC): msgNum: 1544472022"):
                        with self.subTest(stream=stream, diagnostic=diagnostic,
                                          stdout_bytes=stdout_bytes, stderr_bytes=stderr_bytes):
                            stdout = json.dumps(NATIVE)
                            stderr = HOST
                            if stream in ("stdout", "both"):
                                stdout = diagnostic + "\n" + stdout
                            if stream in ("stderr", "both"):
                                stderr = diagnostic + "\n" + stderr
                            parsed = report.parse_replay_result(stdout.encode() if stdout_bytes else stdout,
                                                                stderr.encode() if stderr_bytes else stderr, COMMIT)
                            self.assertEqual(parsed["native"], NATIVE)
                            if stderr_bytes:
                                self.assertIsNone(parsed["host"])
                            else:
                                self.assertEqual(parsed["host"]["count"], 1)
                            self.assertEqual(len(parsed["issues"]), 2 if stderr_bytes else 1)
                            validation = [issue for issue in parsed["issues"] if "Vulkan validation diagnostics" in issue]
                            self.assertEqual(len(validation), 1)
                            self.assertIn("stdout/stderr", validation[0])

        invalid = b"\xff VUID-RuntimeSpirv-Location-06272\n"
        for stream in ("stdout", "stderr"):
            with self.subTest(invalid_utf8_stream=stream):
                stdout = invalid + json.dumps(NATIVE).encode() if stream == "stdout" else json.dumps(NATIVE)
                stderr = invalid + HOST.encode() if stream == "stderr" else HOST
                parsed = report.parse_replay_result(stdout, stderr, COMMIT)
                self.assertIsNone(parsed["native"] if stream == "stdout" else parsed["host"])
                self.assertEqual(len(parsed["issues"]), 2)
                self.assertTrue(any("Vulkan validation diagnostics" in issue for issue in parsed["issues"]))

    def test_contract(self):
        with self.subTest("bounded strict JSON"):
            self.assertEqual(report.load_replay_json(b'{"a":1}'), {"a": 1})
            for value in ('{"a":1,"a":2}', '{"x":{"a":1,"a":2}}', '{"a":NaN}', '{"a":Infinity}', '{"a":1e999}', '{}{}', b'\xff', '[' * 2000):
                with self.assertRaises(ValueError):
                    report.load_replay_json(value)
            with self.assertRaises(ValueError):
                report.load_replay_json("{}", max_bytes=1)

        with self.subTest("complete actual invocation evidence"):
            value = report.parse_replay_result(json.dumps(NATIVE), "before\n" + HOST + "[frame-replay] done\n", COMMIT)
            self.assertEqual(value["native"], NATIVE)
            self.assertEqual(value["host"]["gpu"]["driver"], "Test Driver")
            self.assertEqual(value["host"]["count"], 1)
            self.assertEqual(value["issues"], [])
            self.assertTrue(any("zero does not prove" in item for item in value["unknowns"]))
            self.assertTrue(any("UUID" in item for item in value["unknowns"]))
            self.assertEqual(value["host"]["sha256"], hashlib.sha256(value["host"]["raw"].encode()).hexdigest())
            self.assertEqual(report.parse_replay_host_report(HOST.replace("\n", "\r\n"))["raw"], HOST.replace("\n", "\r\n"))
            self.assertEqual(report.parse_replay_result("[diagnostic] before\n" + json.dumps(NATIVE) + "\n[diagnostic] after\n", HOST)["native"], NATIVE)
            self.assertIsNone(report.parse_replay_result(json.dumps(NATIVE) + "\n" + json.dumps(NATIVE), HOST)["native"])

        with self.subTest("host report duplicates and contradictory identity"):
            host = report.parse_replay_host_report(HOST + "other diagnostic\n" + HOST, COMMIT)
            self.assertEqual(host["count"], 2)
            self.assertTrue(any("more than once" in item for item in host["unknowns"]))
            for text in (HOST + HOST.replace("Test GPU", "Other GPU"), HOST.replace("cpu: Test CPU\n", ""), HOST.replace("[sdl]", "[system]"), HOST.replace("format 1", "format 2"), "", HOST.replace("[environment]\nANYPS5_HOST_REPORT: 1\n", "[environment]\n"), HOST.replace("vendor_id: 0x1234", "vendor_id: 0x1234\nvendor_id: 0x1234")):
                with self.assertRaises(ValueError):
                    report.parse_replay_host_report(text, COMMIT)
            mismatch = report.parse_replay_host_report(HOST, "b" * 40)
            self.assertTrue(any("requested arm" in issue for issue in mismatch["issues"]))

        with self.subTest("empty environment values belong to the host report"):
            raw = HOST.replace("[environment]\n", "[environment]\nANYPS5_GPU: \nAPS5_TRACE: \n")
            parsed = report.parse_replay_host_report(raw, COMMIT)
            self.assertEqual(parsed["environment"], {"ANYPS5_GPU": "", "APS5_TRACE": "", "ANYPS5_HOST_REPORT": "1"})
            self.assertEqual(parsed["raw"], raw)

        with self.subTest("memory facts are optional and complete"):
            memory = "[memory]\nhost_visible_device_local_mib: 256\nhost_import_alignment: 4096\nplaced_maps: unsupported\n"
            raw = HOST + memory
            parsed = report.parse_replay_host_report(raw, COMMIT)
            self.assertEqual(parsed["raw"], raw)
            self.assertEqual(parsed["memory"], {"host_visible_device_local_mib": "256", "host_import_alignment": "4096", "placed_maps": "unsupported"})
            self.assertNotIn("memory", report.parse_replay_host_report(HOST, COMMIT))
            with self.assertRaisesRegex(ValueError, "host report memory is incomplete"):
                report.parse_replay_host_report(raw.replace("placed_maps: unsupported\n", ""), COMMIT)
            with self.assertRaisesRegex(ValueError, "host report memory is incomplete"):
                report.parse_replay_host_report(raw.replace("placed_maps", "resizable_bar"), COMMIT)

        with self.subTest("a diagnostic after the memory facts ends the host report"):
            raw = HOST + "[memory]\nhost_visible_device_local_mib: 256\nhost_import_alignment: 4096\nplaced_maps: unsupported\n"
            parsed = report.parse_replay_host_report(raw + "[float-controls] f16 to f32 NaN results: preserved; f32 to f16 NaN results: preserved (3 ms)\n", COMMIT)
            self.assertEqual(parsed["memory"], {"host_visible_device_local_mib": "256", "host_import_alignment": "4096", "placed_maps": "unsupported"})
            self.assertEqual(parsed["raw"], raw)

        with self.subTest("a diagnostic after the environment ends the host report"):
            parsed = report.parse_replay_host_report(HOST + "agc_frame_replay: the GPU lacks shaderInt64\n", COMMIT)
            self.assertEqual(parsed["environment"], {"ANYPS5_HOST_REPORT": "1"})
            self.assertEqual(parsed["raw"], HOST)

        for key in report.INTEGER_FIELDS:
            with self.subTest("required integer", field=key):
                for replacement in (None, True, -1, 1.5, 1 << 64):
                    native = copy.deepcopy(NATIVE)
                    native[key] = replacement
                    parsed = report.parse_replay_result(json.dumps(native), HOST, COMMIT)
                    self.assertIsNone(parsed["native"])
                    self.assertTrue(parsed["issues"])
        for key in report.NUMBER_FIELDS:
            with self.subTest("required number", field=key):
                for replacement in (None, True, -0.1, "1", float("inf")):
                    native = copy.deepcopy(NATIVE)
                    native[key] = replacement
                    self.assertIsNone(report.parse_replay_result(json.dumps(native), HOST)["native"])

        with self.subTest("health diagnostics preserve observations"):
            for key in ("stale_registrations", "failed_registrations", "pace_timeouts", "of_them_synthesized", "unfinished"):
                native = copy.deepcopy(NATIVE)
                native[key] = 1
                parsed = report.parse_replay_result(json.dumps(native), HOST)
                self.assertEqual(parsed["native"][key], 1)
                self.assertTrue(any(key in issue for issue in parsed["issues"]))
            parsed = report.parse_replay_result(json.dumps(NATIVE), HOST + "[frame-replay] the capture is truncated; replaying the complete records\n")
            self.assertTrue(any("truncated" in issue for issue in parsed["issues"]))
            native = copy.deepcopy(NATIVE)
            native["frames_compared"] = 0
            parsed = report.parse_replay_result(json.dumps(native), HOST)
            self.assertTrue(any("fidelity is unavailable" in item for item in parsed["unknowns"]))
            native["frames_compared"] = 1
            native["pixels_identical"] = 0.9
            self.assertTrue(any("differ" in issue for issue in report.parse_replay_result(json.dumps(native), HOST)["issues"]))

        with self.subTest("native structure and precision"):
            variants = []
            for key in ("frame_ms", "passes", "max_channel_diff"):
                native = copy.deepcopy(NATIVE)
                native.pop(key)
                variants.append(native)
            native = copy.deepcopy(NATIVE)
            native["frame_ms"]["each"] = [20]
            variants.append(native)
            native = copy.deepcopy(NATIVE)
            native["frame_ms"]["each"] = [20.5, 21]
            variants.append(native)
            for native in variants:
                self.assertIsNone(report.parse_replay_result(json.dumps(native), HOST)["native"])
            native = copy.deepcopy(NATIVE)
            native["future_extension"] = {"x": 1}
            self.assertEqual(report.parse_replay_result(json.dumps(native), HOST)["native"], native)
            native = copy.deepcopy(NATIVE)
            native["frames"] = native["passes"][0]["frames"] = 1
            native["frame_ms"]["each"] = []
            self.assertTrue(any("fewer than two" in issue for issue in report.parse_replay_result(json.dumps(native), HOST)["issues"]))

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve() / "tree"
            root.mkdir()
            (root / "sub").mkdir()
            target = root / "sub" / "data.bin"
            target.write_bytes(b"pinned")
            with self.subTest("streamed tree evidence and exclusions"):
                manifest = report.replay_tree_manifest(root)
                self.assertEqual(manifest, [{"path": "sub/data.bin", "bytes": 6, "sha256": hashlib.sha256(b"pinned").hexdigest()}])
                self.assertTrue(report.verify_replay_bundle(root, manifest))
                (root / "report.json").write_text("{}")
                self.assertEqual(report.replay_tree_manifest(root, exclude=("report.json",)), manifest)
                self.assertTrue(report.verify_replay_bundle(root, manifest, exclude=("report.json",)))
                with self.assertRaises(ValueError):
                    report.verify_replay_bundle(root, manifest)
                (root / "report.json").unlink()
                for kwargs in ({"max_bytes": 5}, {"max_files": 0}, {"exclude": ("../escape",)}):
                    with self.assertRaises(ValueError):
                        report.replay_tree_manifest(root, **kwargs)
            with self.subTest("content mutation and manifest path rejection"):
                target.write_bytes(b"mutate")
                with self.assertRaises(ValueError):
                    report.verify_replay_bundle(root, manifest)
                target.write_bytes(b"pinned")
                for name in ("../outside", "/absolute", "C:/absolute", "sub\\data.bin", "sub/./data.bin"):
                    with self.assertRaises(ValueError):
                        report.verify_replay_bundle(root, [{**manifest[0], "path": name}])
                with self.assertRaises(ValueError):
                    report.verify_replay_bundle(root, [manifest[0], manifest[0]])
            with self.subTest("in-read mutation is rejected"):
                original = target.stat()
                changed = Mock(spec=original)
                for key in ("st_dev", "st_ino", "st_mode", "st_size", "st_mtime_ns", "st_ctime_ns", "st_birthtime_ns"):
                    if not hasattr(original, key):
                        continue
                    setattr(changed, key, getattr(original, key))
                changed.st_size += 1
                with patch.object(report.os, "fstat", side_effect=[original, changed]):
                    with self.assertRaisesRegex(ValueError, "changed during hashing"):
                        report.replay_tree_manifest(root)
            with self.subTest("hardlinks are rejected"):
                alias = root / "alias.bin"
                os.link(target, alias)
                try:
                    with self.assertRaisesRegex(ValueError, "hardlinked"):
                        report.replay_tree_manifest(root)
                finally:
                    alias.unlink()
            with self.subTest("directory aliases are rejected"):
                alias = root / "alias"
                if os.name == "nt":
                    command = ["cmd", "/c", "mklink", "/J", str(alias), str(root / "sub")]
                    completed = subprocess.run(command, capture_output=True, encoding="oem", errors="replace")
                    self.assertEqual(completed.returncode, 0, completed.stderr)
                else:
                    alias.symlink_to(root / "sub", target_is_directory=True)
                try:
                    with self.assertRaises(ValueError):
                        report.replay_tree_manifest(root)
                    with self.assertRaises(ValueError):
                        report.replay_tree_manifest(alias)
                finally:
                    if os.name == "nt":
                        alias.rmdir()
                    else:
                        alias.unlink()

        with self.subTest("descriptive report retains failures and self-baseline"):
            assessment = report.parse_replay_result(json.dumps(NATIVE), HOST)
            run = {"arm": "baseline", "phase": "trial", "iteration": 1, "returncode": 0,
                   "timed_out": False, "log_limit": False, "assessment": assessment, "path": "runs/1"}
            payload = {"format": "aps5-frame-replay-comparison/1", "runs": [run, {**run, "arm": "candidate"}, {**run, "returncode": 3}],
                       "inputs": {"baseline": [{"path": "x", "sha256": "a"}], "candidate": [{"path": "x", "sha256": "a"}]},
                       "issues": ["unsafe <script>|value"], "unknowns": [], "recipe": {"arms": {"baseline": {"environment": {}}, "candidate": {"environment": {}}}}, "complete": True}
            rendered = report.replay_comparison_report(payload)
            self.assertEqual(len(rendered["runs"]), 3)
            self.assertEqual(rendered["observations"]["baseline"]["attempted_trials"], 2)
            self.assertEqual(rendered["observations"]["baseline"]["healthy_trials"], 1)
            self.assertEqual(rendered["observations"]["candidate"]["metrics"]["replay_s"]["median"], 0.1)
            self.assertTrue(rendered["self_baseline"])
            self.assertNotIn("observations", payload)
            markdown = report.replay_comparison_report(payload, markdown=True)
            self.assertIn("&lt;script&gt;\\|value", markdown)
            self.assertIn("not title FPS", markdown)
            paired = {**payload, "runs": payload["runs"][:2], "issues": []}
            self.assertEqual(report.replay_comparison_report(paired)["paired_observations"]["fps"]["median_change_pct"], 0)
            blocked = {**paired, "issues": ["different GPU"]}
            self.assertIsNone(report.replay_comparison_report(blocked)["paired_observations"]["fps"]["median_change_pct"])
            changed_settings = copy.deepcopy(paired)
            changed_settings["recipe"]["arms"]["candidate"]["environment"] = {"APS5_DRAW_PIPELINE": "1"}
            self.assertFalse(report.replay_comparison_report(changed_settings)["self_baseline"])
            unreported = copy.deepcopy(paired)
            unreported["runs"][0]["assessment"]["unknowns"].append("CPU identity unavailable")
            self.assertIn("CPU identity unavailable", report.replay_comparison_report(unreported, markdown=True))
            extreme = copy.deepcopy(paired)
            extreme["runs"][0]["assessment"] = copy.deepcopy(extreme["runs"][0]["assessment"])
            extreme["runs"][0]["assessment"]["native"]["fps"] = 1e-320
            self.assertIsNone(report.replay_comparison_report(extreme)["paired_observations"]["fps"]["median_change_pct"])
            payload["runs"] = [{**run, "returncode": 3}]
            empty = report.replay_comparison_report(payload)
            self.assertIsNone(empty["observations"]["baseline"]["metrics"]["fps"]["median"])



class FrameReplaySweepTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()

    def bundle(self, name, *, capture=b"same capture", baseline_environment=None,
               baseline_executable=b"replay executable", candidate_exit=0, missing_candidate=False,
               repeat=None, trials=1, baseline_native=None, candidate_native=None,
               baseline_exit=0, candidate_host=None):
        root = self.root / name
        metadata = {"magic": "aps5-frame-capture 1", "frames": 3, "unreadable_bytes": 0,
                    "host_only_sample_bytes": 0, "warnings": []}
        capture_dir = root / "capture"
        capture_dir.mkdir(parents=True)
        (capture_dir / "capture.json").write_text(json.dumps(metadata), encoding="utf-8")
        (capture_dir / "calls.bin").write_bytes(capture)
        (capture_dir / "memory.bin").write_bytes(b"memory capture")
        for arm_name in ("baseline", "candidate"):
            runtime = root / "runtime" / arm_name
            runtime.mkdir(parents=True)
            (runtime / "replay").write_bytes(baseline_executable if arm_name == "baseline" else b"replay executable")
            (runtime / "inspect").write_bytes(b"capture inspector")
            (runtime / "library.prx").write_bytes(b"project library")
        arm = {"commit": COMMIT, "replay": "replay", "inspect": "inspect", "library_dirs": ["."]}
        recipe = {"format": "aps5-frame-replay-recipe/1", "trials": trials, "warmups": 0,
                  "timeout": 120, "log_mib": 16, "environment": {},
                  "arms": {"baseline": {**arm, "environment": baseline_environment or {}},
                           "candidate": {**arm, "environment": {"APS5_TEST_SETTING": "private setting value"}}}}
        if repeat is not None:
            recipe["repeat"] = repeat
        runs = []
        for iteration in range(1, trials + 1):
            for arm_name in ("baseline", "candidate"):
                if arm_name == "candidate" and missing_candidate:
                    continue
                relative = f"runs/trial-{iteration:02d}-{arm_name}"
                runs.append({"arm": arm_name, "phase": "trial", "iteration": iteration, "path": relative})
                run = root / relative
                run.mkdir(parents=True)
                native = baseline_native if arm_name == "baseline" else candidate_native
                stderr = candidate_host if arm_name == "candidate" and candidate_host is not None else HOST
                code = baseline_exit if arm_name == "baseline" else candidate_exit
                if isinstance(code, list):
                    code = code[iteration - 1]
                (run / "stdout.txt").write_text(json.dumps(NATIVE if native is None else native), encoding="utf-8")
                (run / "stderr.txt").write_text(stderr, encoding="utf-8")
                receipt = {"returncode": code, "timed_out": False, "log_limit": False, "io_errors": []}
                (run / "process.json").write_text(json.dumps(receipt), encoding="utf-8")
        staged = {"capture": capture_dir, **{arm_name: root / "runtime" / arm_name
                                            for arm_name in ("baseline", "candidate")}}
        original = {"format": "aps5-frame-replay-comparison/1", "complete": not missing_candidate,
                    "runs": runs, "recipe": recipe, "issues": [],
                    "inputs": {name: report.replay_tree_manifest(directory) for name, directory in staged.items()}}
        (root / "comparison.json").write_text(json.dumps(original), encoding="utf-8")
        self.seal(root)
        return root

    def seal(self, bundle):
        metadata = {"format": "aps5-frame-replay-comparison/1",
                    "artifacts": report.replay_tree_manifest(bundle, exclude=("report.json", "report.md"))}
        (bundle / "report.json").write_text(json.dumps(metadata), encoding="utf-8")

    def sweep(self, *cases):
        before = report.replay_tree_manifest(self.root)
        command = [sys.executable, str(Path(report.__file__).with_name("frame_replay_sweep.py"))]
        for label, bundle in cases:
            command.extend(("--case", label, str(bundle)))
        result = subprocess.run(command, cwd=self.root, capture_output=True, encoding="utf-8", timeout=20)
        self.assertEqual(report.replay_tree_manifest(self.root), before)
        return result

    def test_self_baseline_compares_effective_environment(self):
        bundle = self.bundle("redundant")
        path = bundle / "comparison.json"
        original = json.loads(path.read_text(encoding="utf-8"))
        recipe = original["recipe"]
        recipe["environment"] = dict(recipe["arms"]["candidate"]["environment"])
        path.write_text(json.dumps(original), encoding="utf-8")
        self.seal(bundle)
        rendered = sweep._offline_report(bundle)
        self.assertTrue(rendered["self_baseline"])
        markdown = report.replay_comparison_report(rendered, markdown=True)
        self.assertIn("Self-baseline: yes", markdown)
        self.assertIn("Self-baselines characterize observed repeatability", markdown)

        self.assertEqual(rendered["paired_observations"]["fps"]["median_change_pct"], 0)
        different_gpu = copy.deepcopy(rendered)
        different_gpu["runs"][1]["assessment"]["host"]["gpu"]["device"] = "Other GPU"
        paired = report.replay_comparison_report(different_gpu)["paired_observations"]
        self.assertIsNone(paired["fps"]["median_change_pct"])

        for override in ({"APS5_TEST_SETTING": "changed"}, {"APS5_OTHER_SETTING": ""}, None):
            with self.subTest(override=override):
                rendered["recipe"]["arms"]["candidate"]["environment"] = override
                self.assertFalse(report.replay_comparison_report(rendered)["self_baseline"])

    def test_renders_success_failure_and_unattempted_cases_from_sealed_evidence(self):
        passed = self.bundle("passed")
        failed = self.bundle("failed", candidate_exit=3)
        incomplete = self.bundle("incomplete", missing_candidate=True)
        result = self.sweep(("Pass | and <tag>", passed), ("*Stops* ~~early~~", failed), ("_Partial_", incomplete))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(r"Pass \| and &lt;tag&gt;", result.stdout)
        self.assertIn(r"\*Stops\* \~\~early\~\~", result.stdout)
        self.assertIn(r"\_Partial\_", result.stdout)
        self.assertIn("APS5_TEST_SETTING", result.stdout)
        self.assertNotIn("private setting value", result.stdout)
        self.assertNotIn(str(self.root), result.stdout)
        self.assertIn("1 / 1 | 0 / 1 | exit 3 (1) | complete", result.stdout)
        self.assertIn("1 / 1 | 0 / 0 | none recorded | incomplete", result.stdout)
        self.assertNotIn("Warm wall ms/frame", result.stdout)
        self.assertNotIn("Warm changes compare", result.stdout)
        explicit = self.sweep(("Pass | and <tag>", self.bundle("passed-r1", repeat=1)),
                              ("*Stops* ~~early~~", self.bundle("failed-r1", candidate_exit=3, repeat=1)),
                              ("_Partial_", self.bundle("incomplete-r1", missing_candidate=True, repeat=1)))
        self.assertEqual(explicit.returncode, 0, explicit.stderr)
        self.assertEqual(explicit.stdout, result.stdout)

    def test_renders_warm_paired_deltas_when_repeat_exceeds_one(self):
        def scaled_warm(ms_scale, gpu_scale):
            native = warm_native()
            for entry in native["passes"]:
                entry["replay_s"] *= ms_scale
                entry["gpu_busy_ms"] = None if gpu_scale is None else entry["gpu_busy_ms"] * gpu_scale
            return native

        base = warm_native()
        faster = self.bundle("faster", repeat=4, trials=2, baseline_native=base,
                             candidate_native=scaled_warm(0.8, 0.9))
        slower = self.bundle("slower", repeat=4, trials=2, baseline_native=base,
                             candidate_native=scaled_warm(1.25, 1.1), candidate_exit=[0, 3])
        no_gpu = self.bundle("no-gpu", repeat=4, trials=2, baseline_native=base,
                             candidate_native=scaled_warm(0.8, None))
        failed = self.bundle("failed", repeat=4, trials=2, baseline_native=base,
                             candidate_native=scaled_warm(0.8, 0.9), candidate_exit=3)
        unpaired = self.bundle("unpaired", repeat=4, trials=2, baseline_native=base,
                               candidate_native=scaled_warm(0.8, 0.9),
                               baseline_exit=[0, 3], candidate_exit=[3, 0])
        mismatched = self.bundle("mismatched", repeat=4, trials=2, baseline_native=base,
                                 candidate_native=scaled_warm(0.8, 0.9),
                                 candidate_host=HOST.replace("Test GPU", "Other GPU"))

        result = self.sweep(("Faster | <1>", faster), ("Slower", slower), ("No GPU", no_gpu),
                            ("Failed", failed), ("Unpaired", unpaired), ("Mismatched", mismatched))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(
            "| Case | Candidate commit | Candidate runtime bytes vs. baseline | Changed environment keys | "
            "Baseline healthy / attempted | Candidate healthy / attempted | Candidate trial outcomes | "
            "Comparison state | Warm wall ms/frame median change (pairs) | "
            "Warm GPU ms/frame median change (pairs) |",
            result.stdout,
        )
        self.assertIn("Warm changes compare each case with its paired baseline trials using passes 2 to 4.", result.stdout)
        self.assertIn(r"| Faster \| &lt;1&gt; | aaaaaaaaaaaa | same | APS5_TEST_SETTING | 2 / 2 | 2 / 2 | healthy (2) | complete | -20% (2 pairs) | -10% (2 pairs) |", result.stdout)
        self.assertIn("| Slower | aaaaaaaaaaaa | same | APS5_TEST_SETTING | 2 / 2 | 1 / 2 | exit 3 (1), healthy (1) | complete | +25% (1 pair) | +10% (1 pair) |", result.stdout)
        self.assertIn("| No GPU | aaaaaaaaaaaa | same | APS5_TEST_SETTING | 2 / 2 | 2 / 2 | healthy (2) | complete | -20% (2 pairs) | unavailable (0 pairs) |", result.stdout)
        self.assertIn("| Failed | aaaaaaaaaaaa | same | APS5_TEST_SETTING | 2 / 2 | 0 / 2 | exit 3 (2) | complete | unavailable (0 pairs) | unavailable (0 pairs) |", result.stdout)
        self.assertIn("| Unpaired | aaaaaaaaaaaa | same | APS5_TEST_SETTING | 1 / 2 | 1 / 2 | exit 3 (1), healthy (1) | complete | unavailable (0 pairs) | unavailable (0 pairs) |", result.stdout)
        self.assertIn("| Mismatched | aaaaaaaaaaaa | same | APS5_TEST_SETTING | 2 / 2 | 2 / 2 | healthy (2) | evidence issues | unavailable (0 pairs) | unavailable (0 pairs) |", result.stdout)

        mixed = self.sweep(("Repeat 1", self.bundle("r1", repeat=1)), ("Repeat 4", faster))
        self.assertEqual(mixed.returncode, 2)
        self.assertIn("baseline settings differ", mixed.stderr)

    def test_refuses_case_aliases_of_one_bundle(self):
        first = self.bundle("passed")
        other = first.with_name("PASSED")
        if not other.exists():
            self.skipTest("needs a case-insensitive filesystem")
        result = self.sweep(("First", first), ("Second", other))
        self.assertEqual(result.returncode, 2)
        self.assertIn("supply distinct comparison bundles", result.stderr)
        self.assertEqual(result.stdout, "")

    def test_preserves_repeated_spaces_in_case_labels(self):
        first, second = self.bundle("first"), self.bundle("second")
        result = self.sweep(("Case A", first), ("Case  A", second))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("| Case A |", result.stdout)
        self.assertIn("| Case &nbsp;A |", result.stdout)

    def test_rejects_labels_that_only_differ_in_edge_spaces(self):
        first = self.bundle("first")
        second = self.bundle("second")
        result = self.sweep(("padded case", first), (" padded case ", second))
        self.assertEqual(result.returncode, 2)
        self.assertIn("distinct", result.stderr)
        self.assertEqual(result.stdout, "")

    def test_refuses_different_capture_or_baseline_settings(self):
        matching = self.bundle("matching")
        other_capture = self.bundle("other-capture", capture=b"different")
        other_flag = self.bundle("other-baseline", baseline_environment={"APS5_OTHER_SETTING": "1"})
        other_binary = self.bundle("other-binary", baseline_executable=b"other baseline build")
        for other, message in ((other_capture, "capture differs"), (other_flag, "baseline settings differ"),
                               (other_binary, "staged baseline")):
            with self.subTest(bundle=other.name):
                result = self.sweep(("First", matching), ("Second", other))
                self.assertEqual(result.returncode, 2)
                self.assertIn(message, result.stderr)
                self.assertEqual(result.stdout, "")

    def test_refuses_tampered_evidence(self):
        first = self.bundle("first")
        second = self.bundle("second")
        (second / "runs" / "trial-01-candidate" / "stdout.txt").write_text("changed", encoding="utf-8")
        result = self.sweep(("First", first), ("Bad", second))
        self.assertEqual(result.returncode, 2)
        self.assertIn("Bad: bundle files differ from their pinned manifest", result.stderr)
        self.assertEqual(result.stdout, "")

    def test_refuses_duplicate_runs_in_sealed_evidence(self):
        first = self.bundle("first")
        duplicate = self.bundle("duplicate")
        comparison_path = duplicate / "comparison.json"
        comparison = json.loads(comparison_path.read_text(encoding="utf-8"))
        comparison["runs"].append(comparison["runs"][1].copy())
        comparison_path.write_text(json.dumps(comparison), encoding="utf-8")
        self.seal(duplicate)

        result = self.sweep(("First", first), ("Duplicate", duplicate))
        self.assertEqual(result.returncode, 2, result.stdout)
        self.assertIn("Duplicate: duplicate run evidence path: runs/trial-01-candidate", result.stderr)
        self.assertEqual(result.stdout, "")

    def test_refuses_run_identity_in_process_evidence(self):
        first = self.bundle("first")
        conflicting = self.bundle("conflicting")
        process_path = conflicting / "runs" / "trial-01-baseline" / "process.json"
        process = json.loads(process_path.read_text(encoding="utf-8"))
        process["arm"] = "candidate"
        process_path.write_text(json.dumps(process), encoding="utf-8")
        self.seal(conflicting)

        result = self.sweep(("First", first), ("Conflicting", conflicting))
        self.assertEqual(result.returncode, 2, result.stdout)
        self.assertIn("Conflicting: process evidence contains run identity: runs/trial-01-baseline", result.stderr)
        self.assertEqual(result.stdout, "")

    def test_escapes_multiline_and_carriage_return_values_in_table_cells(self):
        self.assertEqual(
            sweep._markdown_cell("a\r\nb\rc\nd|<tag>"),
            r"a<br>b<br>c<br>d\|&lt;tag&gt;",
        )

    def test_renders_a_changed_candidate_runtime_and_every_changed_environment_key(self):
        shared = {"APS5_Z_SETTING": "baseline z value", "APS5_A_SETTING": "baseline a value"}
        same = self.bundle("same", baseline_environment=dict(shared))
        changed = self.bundle("changed", baseline_environment=dict(shared))
        (changed / "runtime" / "candidate" / "replay").write_bytes(b"other replay build")
        self.seal(changed)

        result = self.sweep(("Unchanged", same), ("Rebuilt", changed))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("| same |", result.stdout)
        self.assertIn("| different |", result.stdout)
        self.assertIn("APS5_A_SETTING, APS5_TEST_SETTING, APS5_Z_SETTING", result.stdout)
        self.assertNotIn("baseline a value", result.stdout)
        self.assertNotIn("baseline z value", result.stdout)


class FrameReplaySweepContractTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()

    def parse_error(self, *cases):
        command = []
        for label, bundle in cases:
            command.extend(("--case", label, str(bundle)))
        output, errors = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
            with self.assertRaises(SystemExit) as raised:
                sweep.main(command)
        self.assertEqual(raised.exception.code, 2)
        self.assertEqual(output.getvalue(), "")
        return errors.getvalue()

    def test_refuses_a_single_case_and_one_bundle_under_two_paths(self):
        self.assertIn("supply at least two printable case labels that are distinct after trimming edge whitespace",
                      self.parse_error(("Only", self.root / "single")))
        case = self.root / "case"
        self.assertIn("supply distinct comparison bundles",
                      self.parse_error(("First", case), ("Second", case / ".." / "case")))

        case.mkdir()
        with patch.object(Path, "stat", return_value=case.stat()):
            self.assertIn("supply distinct comparison bundles",
                          self.parse_error(("First", case), ("Second", self.root / "alias")))

    def test_refuses_a_repeated_bundle_when_one_stat_fails(self):
        stat = Path.stat
        failed = False

        def fail_once(path, *args, **kwargs):
            nonlocal failed
            if path == self.root and not failed:
                failed = True
                raise OSError("temporary lookup failure")
            return stat(path, *args, **kwargs)

        with patch.object(Path, "stat", fail_once):
            self.assertIn("supply distinct comparison bundles",
                          self.parse_error(("First", self.root), ("Second", self.root)))

    def test_reports_a_missing_bundle_with_its_case_label(self):
        output, errors = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
            code = sweep.main(["--case", "Present", str(self.root / "absent"),
                               "--case", "Missing", str(self.root / "missing")])
        self.assertEqual(code, 2)
        self.assertEqual(output.getvalue(), "")
        self.assertIn("frame_replay_sweep: Present: ", errors.getvalue())

    def test_trial_status_names_the_first_obstacle(self):
        clean = {"timed_out": False, "log_limit": False, "returncode": 0, "assessment": {"issues": []}}
        self.assertEqual(sweep._trial_status(clean), "healthy")
        self.assertEqual(sweep._trial_status({**clean, "assessment": {"issues": ["an issue"]}}), "evidence issue")
        self.assertEqual(sweep._trial_status({**clean, "returncode": 3, "assessment": {"issues": ["an issue"]}}),
                         "exit 3")
        self.assertEqual(sweep._trial_status({**clean, "returncode": None}), "exit unavailable")
        self.assertEqual(sweep._trial_status({**clean, "log_limit": True, "returncode": None}), "log limit")
        self.assertEqual(sweep._trial_status({**clean, "timed_out": True, "log_limit": True, "returncode": None,
                                              "assessment": {"issues": ["an issue"]}}), "timeout")

    def test_arm_settings_reject_an_incomplete_recipe(self):
        for recipe in ({}, {"arms": {"baseline": ARM}}, {"arms": {"candidate": [COMMIT]}}):
            with self.subTest(recipe=recipe):
                with self.assertRaises(ValueError) as raised:
                    sweep._arm_settings(recipe, "candidate")
                self.assertEqual(str(raised.exception), "missing candidate arm recipe")
        for commit in ("a" * 39, "a" * 41, "A" * 40, "g" * 40):
            with self.subTest(commit=commit):
                with self.assertRaises(ValueError) as raised:
                    sweep._arm_settings({"arms": {"candidate": {**ARM, "commit": commit}}}, "candidate")
                self.assertEqual(str(raised.exception), "invalid candidate runtime commit")

    def test_arm_settings_merge_the_shared_environment_under_the_arm(self):
        recipe = {"environment": {"VK_INSTANCE_LAYERS": "VK_LAYER_KHRONOS_validation", "ANYPS5_GPU": "0",
                                  "APS5_ARM_SETTING": "shared value"},
                  "arms": {"candidate": {**ARM, "environment": {"APS5_ARM_SETTING": "arm value"}}}}
        settings = sweep._arm_settings(recipe, "candidate")
        self.assertEqual(sorted(settings), ["commit", "environment", "inspect", "library_dirs", "replay"])
        self.assertEqual(settings["environment"], {"ANYPS5_GPU": "0", "APS5_ARM_SETTING": "arm value",
                                                   "VK_INSTANCE_LAYERS": "VK_LAYER_KHRONOS_validation"})
        self.assertEqual(settings["commit"], COMMIT)
        self.assertEqual(settings["library_dirs"], ["."])

    def test_arm_environment_cannot_choose_the_device(self):
        recipe = {"arms": {"candidate": {**ARM, "environment": {"VK_DEVICE_SELECT": "1"}}}}
        with self.assertRaises(ValueError) as raised:
            sweep._arm_settings(recipe, "candidate")
        self.assertEqual(str(raised.exception), "device selection must be shared by both arms: VK_DEVICE_SELECT")

    def test_profiles_are_refused_as_unpinned_inputs(self):
        for key in ("ANYPS5_PROFILES", "ANYPS5_PROFILE_USER"):
            for recipe in ({"environment": {key: "profiles"}, "arms": {"candidate": ARM}},
                           {"arms": {"candidate": {**ARM, "environment": {key: "profiles"}}}}):
                with self.assertRaises(ValueError) as raised:
                    sweep._arm_settings(recipe, "candidate")
                self.assertEqual(str(raised.exception), f"profile files are read outside the pinned inputs: {key}")

    def test_staged_inputs_select_one_directory_by_whole_name(self):
        sealed = {"artifacts": [{"path": "capture/b.bin", "bytes": 1, "sha256": "b"},
                                {"path": "capture/a.bin", "bytes": 2, "sha256": "a"},
                                {"path": "capture-extra/c.bin", "bytes": 3, "sha256": "c"},
                                {"path": "capture/nested/d.bin", "bytes": 4, "sha256": "d"}]}
        self.assertEqual(sweep._staged_inputs(sealed, "capture"),
                         [("a.bin", 2, "a"), ("b.bin", 1, "b"), ("nested/d.bin", 4, "d")])
        self.assertEqual(sweep._staged_inputs(sealed, "runtime/candidate"), [])


if __name__ == "__main__":
    unittest.main()
