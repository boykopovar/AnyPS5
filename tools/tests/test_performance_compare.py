import copy
from functools import lru_cache
import io
import json
import math
import os
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import performance_compare


SUMMARY = {
    "commit": "abc123", "dirty": False, "env": {"APS5_TRACE_FRAMES": "600:4"},
    "gpu": "GPU", "driver": "Driver 1", "os": "OS 1", "resolution": "1920x1080",
    "window": {"spec": "frames 600:4", "first_present": 600, "ms": 80.0}, "presents": 4,
    "frame_ms": {"p50": 20.0, "p90": 40.0, "p99": 40.0, "max": 40.0},
    "gpu_busy_ms_per_present": 5.0, "worker_busy_pct": {"queue worker 0x0": 50.0},
    "top_phases_ms_per_frame": {"Driver.Packet": 12.0, "Driver.Present": 2.0},
    "trace_dropped": False, "trace": "aps5-trace-abc123-7.json.gz",
}


IDENTITY = {"cpu": 'CPU "X"', "cpu_threads": 16, "memory_mib": 32000,
            "title_id": "PPSA00000", "title": "Example", "content_version": "01.002.000"}


def child_decoder_rejects(text):
    probe = "import json, sys\ntry:\n    json.loads(sys.stdin.read())\nexcept RecursionError:\n    sys.exit(3)\n"
    return subprocess.run([sys.executable, "-c", probe], input=text, text=True, encoding="utf-8",
                          capture_output=True).returncode == 3


@lru_cache(maxsize=2)
def excessive_json_value(opening, closing):
    depth = sys.getrecursionlimit() + 64
    for _ in range(8):
        value = opening * depth + "0" + closing * depth
        if child_decoder_rejects(value):
            return opening * (depth + 128) + "0" + closing * (depth + 128)
        depth *= 2
    raise AssertionError("JSON decoder accepted every bounded nesting probe")


class WorkerComparisonTests(unittest.TestCase):
    def test_worker_changes_are_percentage_points_with_relative_percentages(self):
        before, after = copy.deepcopy(SUMMARY), copy.deepcopy(SUMMARY)
        after["worker_busy_pct"] = {"queue worker 0x0": 75.0}
        report = performance_compare.compare(before, after)
        self.assertEqual(report["worker_busy_pct"], {"queue worker 0x0": {
            "baseline": 50.0, "candidate": 75.0, "change": 25.0, "change_pct": 50.0}})
        self.assertIn("Change (pp)", performance_compare.markdown(report))
        self.assertTrue(any("percentage points" in note for note in report["notes"]))

    def test_missing_workers_and_zero_baselines_keep_unavailable_changes(self):
        before, after = copy.deepcopy(SUMMARY), copy.deepcopy(SUMMARY)
        before["worker_busy_pct"] = {"old": 40.0, "idle": 0.0}
        after["worker_busy_pct"] = {"new": 30.0, "idle": 20.0}
        workers = performance_compare.compare(before, after)["worker_busy_pct"]
        self.assertEqual(list(workers), ["idle", "new", "old"])
        self.assertEqual(workers["idle"], {"baseline": 0.0, "candidate": 20.0, "change": 20.0, "change_pct": None})
        for name in ("new", "old"):
            self.assertIsNone(workers[name]["change"])
            self.assertIsNone(workers[name]["change_pct"])
        self.assertIsNone(workers["new"]["baseline"])
        self.assertIsNone(workers["old"]["candidate"])

    def test_worker_names_are_escaped_in_markdown(self):
        before, after = copy.deepcopy(SUMMARY), copy.deepcopy(SUMMARY)
        before["worker_busy_pct"] = after["worker_busy_pct"] = {"worker|<queue>\nnext": 10.0}
        text = performance_compare.markdown(performance_compare.compare(before, after))
        self.assertIn("worker&#124;&lt;queue&gt; next", text)

    def test_json_and_markdown_cli_include_workers(self):
        with tempfile.TemporaryDirectory() as directory:
            paths = [Path(directory) / name for name in ("before.jsonl", "after.jsonl")]
            for path in paths:
                path.write_text(json.dumps(SUMMARY) + "\n", encoding="utf-8")
            for flags in ([], ["--json"]):
                result = subprocess.run([sys.executable, str(Path(performance_compare.__file__)),
                                         *map(str, paths), *flags], capture_output=True, text=True,
                                        encoding="utf-8", timeout=5)
                self.assertEqual(result.returncode, 0, result.stderr)
                if flags:
                    self.assertEqual(json.loads(result.stdout)["worker_busy_pct"]["queue worker 0x0"]["change"], 0.0)
                else:
                    self.assertIn("queue worker 0x0", result.stdout)
                    self.assertIn("Change (pp)", result.stdout)


class PerformanceCompareTests(unittest.TestCase):
    def test_markdown_distinguishes_missing_context_from_literal_null(self):
        with_title = dict(SUMMARY, title="null")
        for before, after, row in (
                (SUMMARY, with_title, "| title | <em>not recorded</em> | null |"),
                (with_title, SUMMARY, "| title | null | <em>not recorded</em> |")):
            with self.subTest(row=row):
                self.assertIn(row, performance_compare.markdown(performance_compare.compare(before, after)).splitlines())

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.baseline = copy.deepcopy(SUMMARY)
        self.candidate = copy.deepcopy(SUMMARY)
        self.candidate.update(commit="def456", trace="aps5-trace-def456-8.json.gz")
        self.before = Path(self.directory.name) / "before.jsonl"
        self.after = Path(self.directory.name) / "after.jsonl"

    def write(self, path, *records):
        path.write_text("\n" + "\n\n".join(json.dumps(record) for record in records) + "\n", encoding="utf-8")

    def run_cli(self, *args):
        argv = [str(self.before), str(self.after), *args]
        returncode = 0
        with patch.object(sys, "stdout", new_callable=io.StringIO) as output, \
                patch.object(sys, "stderr", new_callable=io.StringIO) as errors:
            try:
                performance_compare.main(argv)
            except SystemExit as error:
                returncode = error.code
        return subprocess.CompletedProcess(argv, returncode, output.getvalue(), errors.getvalue())

    def run_process(self, *args):
        return subprocess.run([sys.executable, str(Path(performance_compare.__file__)), str(self.before), str(self.after), *args],
                              capture_output=True, text=True, encoding="utf-8", timeout=5,
                              env=dict(os.environ, PYTHONIOENCODING="ascii"))

    def test_timings_and_mean_are_compared_without_inverting_percentiles(self):
        self.candidate["window"]["ms"] = 40.0
        self.candidate["frame_ms"] = {"p50": 10.0, "p90": 20.0, "p99": 20.0, "max": 20.0}
        self.candidate["gpu_busy_ms_per_present"] = 3.0
        self.write(self.before, self.baseline)
        self.write(self.after, self.candidate)
        result = self.run_cli("--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stderr, "")
        report = json.loads(result.stdout)
        self.assertEqual(report["metrics_ms"]["frame_ms.p99"],
                         {"baseline": 40.0, "candidate": 20.0, "change": -20.0, "change_pct": -50.0})
        self.assertEqual(report["metrics_ms"]["mean_frame_ms"]["candidate"], 10.0)
        self.assertEqual(report["metrics_ms"]["gpu_busy_ms_per_present"]["change_pct"], -40.0)
        self.assertEqual(report["configuration_differences"], {})
        self.assertEqual(report["baseline"], self.baseline)
        self.assertEqual(report["candidate"], self.candidate)

    def test_frame_output_handle_selects_intervals_only(self):
        self.write(self.before, self.baseline)
        self.write(self.after, self.candidate)
        base = self.before.with_suffix(".log")
        cand = self.after.with_suffix(".log")
        frames = "[FrameTiming] output=0 flip_interval_ms=16\n" * 20
        base.write_text(frames, encoding="utf-8")
        cand.write_text(frames + "[FrameTiming] output=10 flip_interval_ms=80\n" * 4 +
                        "[FrameTiming] flip_interval_ms=120\n", encoding="utf-8")
        pair = ("--frame-intervals-base", str(base), "--frame-intervals-candidate", str(cand))
        all_outputs = json.loads(self.run_cli(*pair, "--json").stdout)
        self.assertEqual(all_outputs["frame_intervals"]["candidate"]["hitches_50ms"], 5)
        flags = (*pair, "--frame-output-handle", "0")
        result = self.run_cli(*flags, "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report["metrics_ms"], all_outputs["metrics_ms"])
        self.assertEqual(report["frame_intervals"]["candidate"]["count"], 20)
        self.assertEqual(report["frame_intervals"]["deltas"]["p99_ms"]["change"], 0)
        self.assertIn("Frame intervals selected for output handle 0.", report["notes"])
        self.assertIn("Frame intervals selected for output handle 0.", self.run_cli(*flags).stdout)

        for args, message in (
            (("--frame-output-handle", "0"), "requires both frame interval files"),
            ((*pair, "--frame-output-handle", "10"), f"{base}: no frame intervals found for output handle 10"),
            ((*pair, "--frame-output-handle", "-1"), "must be between 0 and 4294967295"),
            ((*pair, "--frame-output-handle", "4294967296"), "must be between 0 and 4294967295"),
        ):
            with self.subTest(args=args):
                error = self.run_cli(*args)
                self.assertEqual(error.returncode, 2)
                self.assertIn(message, error.stderr)
                self.assertEqual(error.stdout, "")

    def test_mean_uses_each_captures_own_present_count(self):
        self.candidate["presents"] = 8
        report = performance_compare.compare(self.baseline, self.candidate)
        self.assertEqual(report["metrics_ms"]["mean_frame_ms"]["change_pct"], -50.0)

    def test_zero_baseline_and_missing_top_phases_are_not_fake_improvements(self):
        self.baseline["gpu_busy_ms_per_present"] = 0.0
        self.candidate["top_phases_ms_per_frame"] = {"Driver.Packet": 18.0, "Driver.NewPhase": 1.0}
        report = performance_compare.compare(self.baseline, self.candidate)
        self.assertIsNone(report["metrics_ms"]["gpu_busy_ms_per_present"]["change_pct"])
        self.assertEqual(report["metrics_ms"]["gpu_busy_ms_per_present"]["change"], 5.0)
        self.assertEqual(report["top_phases_ms_per_frame"]["Driver.Packet"]["change_pct"], 50.0)
        for phase in ("Driver.Present", "Driver.NewPhase"):
            self.assertIsNone(report["top_phases_ms_per_frame"][phase]["change"])
            self.assertIsNone(report["top_phases_ms_per_frame"][phase]["change_pct"])
        self.assertIn("n/a", performance_compare.markdown(report))

    def test_ranked_out_phases_use_each_captures_recorded_total(self):
        self.baseline.update(top_phases_ms_per_frame={"falling": 8.25, "steady": 1},
                             phase_totals_ms={"rising": 16, "steady": 4.1, "other": 4})
        self.candidate.update(presents=8, top_phases_ms_per_frame={"rising": 12, "steady": 1},
                              phase_totals_ms={"falling": 0, "steady": 8.1, "other": 2})
        self.write(self.before, self.baseline)
        self.write(self.after, self.candidate)
        result = self.run_cli("--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        phases = json.loads(result.stdout)["top_phases_ms_per_frame"]
        self.assertEqual(phases["rising"], {"baseline": 4, "candidate": 12, "change": 8, "change_pct": 200})
        self.assertEqual(phases["falling"], {"baseline": 8.25, "candidate": 0, "change": -8.25, "change_pct": -100})
        self.assertEqual(phases["steady"]["change"], 0)
        self.assertNotIn("other", phases)

    def test_rank_changes_compare_phase_totals_at_the_same_precision(self):
        self.baseline.update(presents=1000, top_phases_ms_per_frame={"falling": 0.001},
                             phase_totals_ms={"falling": 0.600, "rising": 0.400})
        self.candidate.update(presents=500, top_phases_ms_per_frame={"rising": 0.000},
                              phase_totals_ms={"falling": 0.100, "rising": 0.200})
        phases = performance_compare.compare(self.baseline, self.candidate)["top_phases_ms_per_frame"]
        self.assertEqual(phases["rising"], {"baseline": 0.0004, "candidate": 0.0004, "change": 0, "change_pct": 0})
        self.assertEqual(phases["falling"]["baseline"], 0.0006)
        self.assertEqual(phases["falling"]["candidate"], 0.0002)
        self.assertAlmostEqual(phases["falling"]["change_pct"], -200 / 3)

    def test_exact_trace_selection_does_not_pick_the_last_session(self):
        self.write(self.before, self.baseline, self.candidate)
        self.write(self.after, self.candidate, self.baseline)
        original = (self.before.read_bytes(), self.after.read_bytes())
        result = self.run_cli("--baseline-trace", self.baseline["trace"], "--candidate-trace", self.candidate["trace"], "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report["baseline"]["commit"], "abc123")
        self.assertEqual(report["candidate"]["commit"], "def456")
        self.assertEqual((self.before.read_bytes(), self.after.read_bytes()), original)

    def test_physical_line_selects_periodic_summaries_with_duplicate_trace_fields(self):
        for record in (self.baseline, self.candidate):
            record.update(trace="", env={"APS5_TRACE_SUMMARY_EVERY": "10"})
            record["window"]["spec"] = "summary_every 10"
        self.write(self.before, self.candidate, self.baseline)
        self.write(self.after, self.candidate, self.baseline)

        ambiguous = self.run_cli("--baseline-trace=")
        self.assertEqual(ambiguous.returncode, 2)
        self.assertIn("matching trace '', found 2", ambiguous.stderr)

        result = self.run_cli("--baseline-line", "4", "--candidate-line", "2", "--require-matching-context", "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report["baseline"], self.baseline)
        self.assertEqual(report["candidate"], self.candidate)

    def test_invalid_line_selections_fail_without_output(self):
        self.write(self.before, self.baseline, self.candidate)
        self.write(self.after, self.candidate)
        for options, message in (
                (["--baseline-line", "0"], "line number must be a positive integer"),
                (["--baseline-line", "2", "--candidate-line", "3"], ":3: expected a summary on this line"),
                (["--baseline-line", "3"], ":3: expected a summary on this line"),
                (["--baseline-line", "2", "--baseline-trace="], "--baseline-trace")):
            with self.subTest(options=options):
                result = self.run_cli(*options)
                self.assertEqual(result.returncode, 2)
                self.assertEqual(result.stdout, "")
                self.assertIn(message, result.stderr)

    def test_empty_ambiguous_missing_and_duplicate_selections_fail(self):
        self.write(self.after, self.candidate)
        for records, selector, count in (([], [], 0), ([self.baseline, self.candidate], [], 2),
                                         ([self.baseline], ["--baseline-trace", "absent"], 0),
                                         ([self.baseline, self.baseline], ["--baseline-trace", self.baseline["trace"]], 2)):
            with self.subTest(records=len(records), selector=selector):
                self.write(self.before, *records)
                result = self.run_cli(*selector)
                self.assertEqual(result.returncode, 2)
                self.assertEqual(result.stdout, "")
                self.assertIn(f"found {count}", result.stderr)
                self.assertNotIn("Traceback", result.stderr)

    def test_configuration_differences_and_incomplete_evidence_are_visible(self):
        self.candidate.update(gpu="Other GPU", driver="Driver 2", os="OS 2", resolution="1280x720",
                              dirty=True, trace_dropped=True)
        self.candidate["window"].update(spec="frames 800:4", first_present=800)
        self.candidate["env"] = {"APS5_TRACE_FRAMES": "800:4", "APS5_WORKER_AFFINITY": "1"}
        report = performance_compare.compare(self.baseline, self.candidate)
        self.assertEqual(set(report["configuration_differences"]),
                         {"gpu", "driver", "os", "resolution", "window.spec", "window.first_present",
                          "env.APS5_TRACE_FRAMES", "env.APS5_WORKER_AFFINITY"})
        self.assertIsNone(report["configuration_differences"]["env.APS5_WORKER_AFFINITY"]["baseline"])
        rendered = performance_compare.markdown(report)
        for text in ("Other GPU", "Driver 2", "source tree is dirty", "trace events were dropped", "do not isolate"):
            self.assertIn(text, rendered)

    def test_trace_loss_and_totals_overflow_are_reported_separately(self):
        for label in ("baseline", "candidate"):
            for totals_full in (False, True):
                for events_lost in (None, 0, 7):
                    for args in ((), ("--json",)):
                        with self.subTest(label=label, totals_full=totals_full, events_lost=events_lost, args=args):
                            baseline = copy.deepcopy(self.baseline)
                            candidate = copy.deepcopy(self.candidate)
                            summary = baseline if label == "baseline" else candidate
                            details = {"totals_full": totals_full}
                            if events_lost is not None:
                                details["events_lost"] = events_lost
                            summary["trace_dropped"] = totals_full or bool(events_lost)
                            summary["trace_dropped_threads"] = {"queue worker 0x0": details}
                            self.write(self.before, baseline)
                            self.write(self.after, candidate)
                            result = self.run_cli(*args)
                            self.assertEqual(result.returncode, 0, result.stderr)
                            output = "\n".join(json.loads(result.stdout)["notes"]) if args else result.stdout
                            self.assertEqual(f"{label}: phase totals are incomplete" in output, totals_full)
                            self.assertEqual(f"{label}: trace events were dropped" in output, bool(events_lost))
                            if totals_full:
                                self.assertNotIn("work included in phase totals", output)

    def test_trace_loss_and_totals_overflow_on_different_threads_are_both_reported(self):
        self.candidate.update(trace_dropped=True, trace_dropped_threads={
            "gpu": {"events_lost": 3, "totals_full": False},
            "presenter": {"totals_full": True},
        })
        self.write(self.before, self.baseline)
        self.write(self.after, self.candidate)
        result = self.run_cli("--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        notes = "\n".join(report["notes"])
        self.assertIn("candidate: phase totals are incomplete", notes)
        self.assertIn("candidate: trace events were dropped", notes)
        self.assertNotIn("work included in phase totals", notes)
        self.assertEqual(report["metrics_ms"]["frame_ms.p50"]["change"], 0)
        self.assertEqual(report["candidate"], self.candidate)

    def test_thread_loss_cannot_disagree_with_the_aggregate_flag(self):
        self.write(self.before, self.baseline)
        for details in ({"events_lost": 3}, {"totals_full": True}):
            self.candidate.update(trace_dropped=False, trace_dropped_threads={"worker": details})
            self.write(self.after, self.candidate)
            for args in ((), ("--json",)):
                with self.subTest(details=details, args=args):
                    result = self.run_process(*args)
                    self.assertEqual(result.returncode, 2, result.stderr)
                    self.assertEqual(result.stdout, "")
                    self.assertIn("after.jsonl:2: trace_dropped_threads.worker disagrees with trace_dropped",
                                  result.stderr)

    def test_unbound_counts_require_drop_flag(self):
        self.write(self.before, self.baseline)
        for draw, storage in ((7, 0), (0, 3), (7, 3), (0, 0)):
            with self.subTest(draw=draw, storage=storage):
                candidate = dict(self.candidate, owned_draw_counts={"OwnedDraw.unbound": draw},
                                 owned_storage_counts={"OwnedStorage.unbound": storage})
                self.write(self.after, candidate)
                result = self.run_cli("--json")
                if draw or storage:
                    self.assertEqual(result.returncode, 2, result.stderr)
                    self.assertEqual(result.stdout, "")
                    self.assertIn("after.jsonl:2: unbound counts disagree with trace_dropped", result.stderr)
                    candidate["trace_dropped"] = True
                    self.write(self.after, candidate)
                    result = self.run_cli("--json")
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(json.loads(result.stdout)["candidate"], candidate)

    def test_unbound_counts_and_thread_event_loss_are_reported_independently(self):
        for draw, storage in ((3, 0), (0, 2), (3, 2)):
            for lost in (0, 2):
                with self.subTest(draw=draw, storage=storage, lost=lost):
                    candidate = dict(self.candidate, trace_dropped=True, owned_draw_counts={"OwnedDraw.unbound": draw},
                                     owned_storage_counts={"OwnedStorage.unbound": storage})
                    if lost:
                        candidate["trace_dropped_threads"] = {"worker": {"events_lost": lost}}
                    notes = "\n".join(performance_compare.compare(self.baseline, candidate)["notes"])
                    self.assertEqual("candidate: 3 unbound draw" in notes, bool(draw))
                    self.assertEqual("candidate: 2 unbound storage" in notes, bool(storage))
                    self.assertEqual("candidate: trace events were dropped" in notes, bool(lost))

    def test_legacy_trace_loss_warning_is_preserved_without_thread_details(self):
        for dropped in (False, True):
            with self.subTest(dropped=dropped):
                self.candidate["trace_dropped"] = dropped
                report = performance_compare.compare(self.baseline, self.candidate)
                warning = "candidate: trace events were dropped; the event trace omits some of the work included in phase totals."
                self.assertEqual(warning in report["notes"], dropped)
                self.assertNotIn("phase totals are incomplete", "\n".join(report["notes"]))

    def test_invalid_trace_loss_details_are_rejected_with_location(self):
        for details in (None, [], {"worker": None}, {"worker": {"totals_full": 1}},
                        {"worker": {"events_lost": True}}, {"worker": {"events_lost": -1}}):
            with self.subTest(details=details):
                self.baseline["trace_dropped_threads"] = details
                self.write(self.before, self.baseline)
                self.write(self.after, self.candidate)
                result = self.run_cli("--json")
                self.assertEqual(result.returncode, 2)
                self.assertEqual(result.stdout, "")
                self.assertIn("before.jsonl:2:", result.stderr)
                self.assertNotIn("Traceback", result.stderr)

    def test_native_summary_field_widths(self):
        fields = (
            (("cpu_threads",), 32),
            (("memory_mib",), 64),
            (("window", "first_present"), 64),
            (("presents",), 64),
            (("graphics_track", "Graphics.Copy"), 64),
            (("owned_draw_counts", "OwnedDraw.unbound"), 64),
            (("owned_storage_counts", "OwnedStorage.unbound"), 64),
        )
        for path, bits in fields:
            for value in (1 << bits, (1 << bits) + 1, 10**100):
                with self.subTest(path=path, value=value):
                    document = copy.deepcopy(self.baseline)
                    parent = document
                    for part in path[:-1]:
                        parent = parent.setdefault(part, {})
                    parent[path[-1]] = value
                    with self.assertRaisesRegex(ValueError, rf"{'.'.join(path)}.*unsigned {bits}"):
                        performance_compare.validate(document)

    def test_native_unsigned_maxima(self):
        maximum = 2**64 - 1
        document = dict(self.baseline, cpu_threads=2**32 - 1, memory_mib=maximum, presents=maximum, trace_dropped=True,
                        window=dict(self.baseline["window"], first_present=maximum),
                        graphics_track={"Graphics.Copy": maximum}, owned_draw_counts={"OwnedDraw.unbound": maximum})
        self.assertEqual(performance_compare.validate(document), document)

    def test_unknown_metadata_is_not_a_claim_of_equivalent_machines(self):
        self.baseline.update(dirty=None, gpu="", driver="")
        report = performance_compare.compare(self.baseline, self.candidate)
        notes = "\n".join(report["notes"])
        self.assertIn("state is unknown", notes)
        self.assertIn("missing configuration: gpu, driver", notes)
        self.assertIn("cannot verify the physical machine or scene", notes)
        self.assertIn("cpu", notes)
        self.assertIn("title_id", notes)

    def test_invalid_metric_and_metadata_shapes_are_rejected_with_location(self):
        cases = [(("presents",), value) for value in (0, -1, True, 1.5, 10 ** 400)]
        cases += [(("window", "ms"), value) for value in (0, -1, True, "10", None, float("nan"), float("inf"))]
        cases += [(("frame_ms", "p50"), -1), (("frame_ms", "p50"), 50), (("frame_ms",), []),
                  (("gpu_busy_ms_per_present",), float("-inf")), (("window",), None),
                  (("window", "first_present"), True), (("env",), []), (("env",), {"APS5_TRACE_FRAMES": 4}),
                  (("trace_dropped",), "false"), (("dirty",), 1), (("trace",), None),
                  (("phase_totals_ms",), []), (("phase_totals_ms",), {"phase": -1}),
                  (("top_phases_ms_per_frame",), []), (("top_phases_ms_per_frame",), {"phase": -1})]
        cases += [((field,), value) for field in ("cpu", "title_id", "title", "content_version")
                  for value in (None, True, 12, [])]
        cases += [((field,), value) for field in ("cpu_threads", "memory_mib")
                  for value in (None, True, -1, 1.5, "16")]
        for path, value in cases:
            with self.subTest(path=path, value=value):
                invalid = copy.deepcopy(self.baseline)
                target = invalid
                for key in path[:-1]:
                    target = target[key]
                target[path[-1]] = value
                self.write(self.before, invalid)
                with self.assertRaisesRegex(ValueError, r"before.jsonl:2:"):
                    performance_compare.load_summary(self.before)

    def test_invalid_worker_busy_percentages_are_rejected_with_location(self):
        for workers in (None, [], {"worker": "busy"}, {"worker": True},
                        {"worker": -1}, {"worker": float("inf")}):
            with self.subTest(workers=workers):
                self.baseline["worker_busy_pct"] = workers
                self.write(self.before, self.baseline)
                with self.assertRaisesRegex(ValueError, r"before.jsonl:2: worker_busy_pct"):
                    performance_compare.load_summary(self.before)

    def test_worker_busy_share_above_one_hundred_remains_valid(self):
        self.baseline["worker_busy_pct"] = {"queue worker 0x0": 125.0}
        self.assertIs(performance_compare.validate(self.baseline), self.baseline)

    def test_bad_json_and_missing_file_produce_only_a_cli_error(self):
        self.write(self.after, self.candidate)
        for content in ("{bad json", "[]", "{}", '{"frame_ms": Infinity}'):
            with self.subTest(content=content):
                self.before.write_text(content, encoding="utf-8")
                result = self.run_cli("--json")
                self.assertEqual(result.returncode, 2)
                self.assertEqual(result.stdout, "")
                self.assertIn("before.jsonl:1:", result.stderr)
                self.assertNotIn("Traceback", result.stderr)
        self.before.unlink()
        result = self.run_cli()
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, "")
        self.assertNotIn("Traceback", result.stderr)

    def test_duplicate_json_fields_are_rejected_at_every_object_level(self):
        record = json.dumps(self.baseline)
        duplicates = (
            (record.replace('"commit": "abc123"', '"commit": "wrong", "commit": "abc123"', 1), "commit"),
            (record.replace('"spec": "frames 600:4"', '"spec": "seconds 0:1", "spec": "frames 600:4"', 1), "spec"),
            (record.replace('"Driver.Packet": 12.0', '"Driver.Packet": 1.0, "Driver.Packet": 12.0', 1), "Driver.Packet"),
        )
        for content, field in duplicates:
            with self.subTest(field=field):
                self.before.write_text(content + "\n", encoding="utf-8")
                original = self.before.read_bytes()
                with self.assertRaises(ValueError) as raised:
                    performance_compare.load_summary(self.before)
                self.assertIn(f"before.jsonl:1: duplicate JSON field: {field!r}", str(raised.exception))
                self.assertIsInstance(raised.exception.__cause__, ValueError)
                self.assertEqual(self.before.read_bytes(), original)

    def test_nonfinite_metadata_reports_the_summary_line_in_both_output_modes(self):
        self.write(self.after, self.candidate)
        for token in ("NaN", "Infinity", "-Infinity", "1e309", "-1e309"):
            record = json.dumps(self.baseline)[:-1] + ', "extra": {"measurements": [' + token + "]}}"
            self.before.write_text("\n" + record + "\n", encoding="utf-8")
            for args in ((), ("--json",)):
                with self.subTest(token=token, args=args):
                    result = self.run_process(*args)
                    self.assertEqual(result.returncode, 2, result.stderr)
                    self.assertEqual(result.stdout, "")
                    self.assertIn(f"{self.before}:2: summary contains a non-finite JSON number", result.stderr)

    def test_percentage_overflow_is_an_error(self):
        self.baseline["gpu_busy_ms_per_present"] = 1e-308
        self.candidate["gpu_busy_ms_per_present"] = 1e308
        self.write(self.before, self.baseline)
        self.write(self.after, self.candidate)
        result = self.run_cli("--json")
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, "")
        self.assertIn("finite numeric range", result.stderr)

    def test_excessive_json_nesting_reports_the_input_location(self):
        for opening, closing in (("[", "]"), ('{"nested":', "}")):
            with self.subTest(opening=opening):
                record = json.dumps(self.baseline)[:-1] + ', "extra": ' + excessive_json_value(opening, closing) + "}"
                self.before.write_text("\n\n" + record + "\n", encoding="utf-8")
                with self.assertRaisesRegex(ValueError, r"before.jsonl:3:") as error:
                    performance_compare.load_summary(self.before)
                self.assertIsInstance(error.exception.__cause__, RecursionError)

    def test_excessive_json_nesting_produces_only_a_cli_error(self):
        cases = ((self.before, "[", "]", ()), (self.before, '{"nested":', "}", ("--json",)),
                 (self.after, "[", "]", ("--json",)), (self.after, '{"nested":', "}", ()))
        for path, opening, closing, args in cases:
            with self.subTest(path=path.name, opening=opening, args=args):
                self.write(self.before, self.baseline)
                self.write(self.after, self.candidate)
                record = json.dumps(self.baseline)[:-1] + ', "extra": ' + excessive_json_value(opening, closing) + "}"
                path.write_text("\n\n" + record + "\n", encoding="utf-8")
                original = (self.before.read_bytes(), self.after.read_bytes())
                result = self.run_process(*args)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertEqual(result.stdout, "")
                self.assertIn(f"{path}:3:", result.stderr)
                self.assertNotIn("Traceback", result.stderr)
                self.assertEqual((self.before.read_bytes(), self.after.read_bytes()), original)

    def test_json_report_recursion_produces_only_a_cli_error(self):
        self.write(self.before, self.baseline)
        self.write(self.after, self.candidate)
        with patch.object(performance_compare.json, "dumps", side_effect=RecursionError("report nesting is too deep")), \
                patch.object(sys, "stdout", new_callable=io.StringIO) as output, \
                patch.object(sys, "stderr", new_callable=io.StringIO) as errors:
            with self.assertRaises(SystemExit) as error:
                performance_compare.main([str(self.before), str(self.after), "--json"])
        self.assertEqual(error.exception.code, 2)
        self.assertEqual(output.getvalue(), "")
        self.assertIn("JSON report: report nesting is too deep", errors.getvalue())
        self.assertNotIn("Traceback", errors.getvalue())

    def test_supported_nested_metadata_is_preserved(self):
        metadata = {"value": 7}
        for depth in range(16):
            metadata = {"nested": [metadata]}
        self.baseline["extra"] = metadata
        self.write(self.before, self.baseline)
        self.write(self.after, self.candidate)
        with patch.object(sys, "stdout", new_callable=io.StringIO) as output, \
                patch.object(sys, "stderr", new_callable=io.StringIO) as errors:
            performance_compare.main([str(self.before), str(self.after), "--json"])
            self.assertEqual(errors.getvalue(), "")
            self.assertEqual(json.loads(output.getvalue())["baseline"]["extra"], metadata)

    def test_markdown_reports_deltas_and_escapes_table_values(self):
        self.candidate["frame_ms"]["max"] = 60.0
        self.candidate["gpu"] = "GPU | <vendor>\nline"
        self.write(self.before, self.baseline)
        self.write(self.after, self.candidate)
        result = self.run_cli()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("| frame_ms.max | 40.000 | 60.000 | +20.000 | +50.000 |", result.stdout)
        self.assertIn("GPU &#124; &lt;vendor&gt; line", result.stdout)
        self.assertIn("abc123", result.stdout)
        self.assertIn("def456", result.stdout)

    def test_utf8_paths_and_metadata_work_with_a_non_utf8_output_default(self):
        self.before = Path(self.directory.name) / "avant-\u00e9.jsonl"
        self.candidate["gpu"] = "GPU \u03a9"
        self.write(self.before, self.baseline)
        self.write(self.after, self.candidate)
        for args in ((), ("--json",)):
            with self.subTest(args=args):
                result = self.run_process(*args)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn("GPU \u03a9", result.stdout)
        self.before.write_text("bad", encoding="utf-8")
        result = self.run_process()
        self.assertEqual(result.returncode, 2)
        self.assertIn("avant-\u00e9.jsonl:1:", result.stderr)

    def test_invalid_utf8_identifies_the_summary_file(self):
        self.write(self.before, self.baseline)
        self.after.write_bytes(b"\xff")
        result = self.run_cli("--json")
        self.assertEqual(result.returncode, 2)
        self.assertIn(self.after.name, result.stderr)

    def test_bom_summary_loads(self):
        self.before.write_text(json.dumps(self.baseline) + "\n", encoding="utf-8-sig")
        self.write(self.after, self.candidate)
        self.assertEqual(performance_compare.load_summary(self.before), self.baseline)
        result = self.run_cli("--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(json.loads(result.stdout)["baseline"], self.baseline)

    def test_matching_recorded_machine_and_title_context_is_accepted(self):
        self.baseline.update(IDENTITY)
        self.candidate.update(IDENTITY)
        self.write(self.before, self.baseline)
        self.write(self.after, self.candidate)
        result = self.run_cli("--require-matching-context", "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report["configuration_differences"], {})
        self.assertEqual(report["baseline"], self.baseline)
        self.assertEqual(report["candidate"], self.candidate)
        self.assertNotIn("missing configuration", "\n".join(report["notes"]))
        for key in ("cpu_threads", "memory_mib"):
            with self.subTest(unknown=key):
                self.baseline[key] = self.candidate[key] = 0
                performance_compare.validate(self.baseline)
                report = performance_compare.compare(self.baseline, self.candidate)
                self.assertEqual(report["configuration_differences"], {})
                self.assertIn(key, "\n".join(report["notes"]))

    def test_recorded_identity_differences_are_reported_and_rejected_in_strict_mode(self):
        self.baseline.update(IDENTITY)
        self.write(self.before, self.baseline)
        changes = {"cpu": "Other CPU", "cpu_threads": 8, "memory_mib": 16000,
                   "title_id": "PPSA00001", "title": "Other title", "content_version": "01.003.000"}
        for key, value in changes.items():
            with self.subTest(key=key):
                candidate = {**self.candidate, **IDENTITY, key: value}
                expected = {key: {"baseline": IDENTITY[key], "candidate": value}}
                self.assertEqual(performance_compare.compare(self.baseline, candidate)["configuration_differences"], expected)
                self.write(self.after, candidate)
                result = self.run_cli("--json")
                self.assertEqual(result.returncode, 0, result.stderr)
                report = json.loads(result.stdout)
                self.assertEqual(report["configuration_differences"], expected)
                self.assertEqual(report["metrics_ms"]["frame_ms.p50"]["change"], 0)
                result = self.run_cli("--require-matching-context", "--json")
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertEqual(result.stdout, "")
                self.assertIn(f"recorded configuration differs: {key}", result.stderr)
                self.assertNotIn("Traceback", result.stderr)

    def test_missing_identity_is_distinct_from_known_identity_but_legacy_summaries_still_work(self):
        for key in IDENTITY:
            for label in ("baseline", "candidate"):
                with self.subTest(key=key, missing=label):
                    baseline = {**self.baseline, **IDENTITY}
                    candidate = {**self.candidate, **IDENTITY}
                    (baseline if label == "baseline" else candidate).pop(key)
                    report = performance_compare.compare(baseline, candidate)
                    self.assertEqual(report["configuration_differences"],
                                     {key: {"baseline": baseline.get(key), "candidate": candidate.get(key)}})
                    self.assertIn(f"{label}: missing configuration: {key}.", report["notes"])
        self.write(self.before, self.baseline)
        self.write(self.after, self.candidate)
        result = self.run_cli("--require-matching-context", "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report["configuration_differences"], {})
        self.assertIn("cpu", "\n".join(report["notes"]))
        self.assertIn("title_id", "\n".join(report["notes"]))
        self.write(self.after, {**self.candidate, **IDENTITY})
        result = self.run_cli("--require-matching-context")
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertEqual(result.stdout, "")
        for key in IDENTITY:
            self.assertIn(key, result.stderr)

    def test_recorded_identity_differences_are_escaped_in_markdown(self):
        self.baseline.update(IDENTITY)
        self.candidate.update(IDENTITY, cpu="CPU | <\u03a9>\nline", title="Other title", content_version="02.000.000")
        self.write(self.before, self.baseline)
        self.write(self.after, self.candidate)
        result = self.run_cli()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("CPU &#124; &lt;\u03a9&gt; line", result.stdout)
        self.assertIn("| title | Example | Other title |", result.stdout)
        self.assertIn("| content_version | 01.002.000 | 02.000.000 |", result.stdout)

    def test_matching_context_can_be_required_without_a_timing_verdict(self):
        self.write(self.before, self.baseline)
        self.candidate["frame_ms"]["max"] = 100.0
        self.write(self.after, self.candidate)
        result = self.run_cli("--require-matching-context", "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(json.loads(result.stdout)["metrics_ms"]["frame_ms.max"]["change"], 60.0)
        for field in ("gpu", "driver", "os", "resolution"):
            with self.subTest(field=field):
                candidate = copy.deepcopy(self.candidate)
                candidate[field] += " changed"
                self.write(self.after, candidate)
                result = self.run_cli("--require-matching-context")
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertIn(field, result.stderr)
                self.assertEqual(result.stdout, "")
                self.assertEqual(self.run_cli().returncode, 0)
        for key, value in (("window", dict(self.candidate["window"], first_present=900)),
                           ("env", {"APS5_TRACE_FRAMES": "900:4"})):
            with self.subTest(key=key):
                candidate = copy.deepcopy(self.candidate)
                candidate[key] = value
                self.write(self.after, candidate)
                self.assertEqual(self.run_cli("--require-matching-context").returncode, 2)

    def test_trace_output_directory_does_not_change_the_comparison_context(self):
        self.write(self.before, self.baseline)
        self.candidate["env"]["APS5_TRACE_DIR"] = "<path>"
        self.write(self.after, self.candidate)

        result = self.run_cli("--require-matching-context", "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report["configuration_differences"], {})
        self.assertEqual(report["candidate"]["env"]["APS5_TRACE_DIR"], "<path>")

    def test_timed_windows_allow_different_first_present_counters(self):
        for summary in (self.baseline, self.candidate):
            summary["env"] = {"APS5_TRACE_SECONDS": "270:20"}
            summary["window"].update(spec="seconds 270:20", ms=20000.0)
        self.baseline["window"]["first_present"] = 1010
        self.candidate["window"]["first_present"] = 700
        self.baseline["presents"] = 20
        self.candidate["presents"] = 40
        self.write(self.before, self.baseline)
        self.write(self.after, self.candidate)
        result = self.run_cli("--require-matching-context", "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report["configuration_differences"], {})
        self.assertEqual(report["baseline"], self.baseline)
        self.assertEqual(report["candidate"], self.candidate)
        self.assertEqual(report["metrics_ms"]["mean_frame_ms"]["change_pct"], -50.0)

    def test_timed_windows_still_require_matching_requested_windows(self):
        for summary in (self.baseline, self.candidate):
            summary["env"] = {"APS5_TRACE_SECONDS": "270:20"}
            summary["window"]["spec"] = "seconds 270:20"
        self.candidate["window"].update(spec="seconds 280:20", first_present=700)
        report = performance_compare.compare(self.baseline, self.candidate)
        self.assertEqual(set(report["configuration_differences"]), {"window.spec"})
        self.write(self.before, self.baseline)
        self.write(self.after, self.candidate)
        result = self.run_cli("--require-matching-context")
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertIn("window.spec", result.stderr)

    def test_periodic_summaries_allow_different_first_present_counters(self):
        for summary in (self.baseline, self.candidate):
            summary["env"] = {"APS5_TRACE_SUMMARY_EVERY": "10"}
            summary["window"].update(spec="summary_every 10", ms=10000.0)
        self.baseline["window"]["first_present"] = 2932
        self.candidate["window"]["first_present"] = 2992
        self.baseline["presents"] = 172
        self.candidate["presents"] = 176
        self.write(self.before, self.baseline)
        self.write(self.after, self.candidate)
        result = self.run_cli("--require-matching-context", "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(json.loads(result.stdout)["configuration_differences"], {})

    def test_periodic_summaries_still_require_the_same_interval(self):
        for summary in (self.baseline, self.candidate):
            summary["env"] = {"APS5_TRACE_SUMMARY_EVERY": "10"}
            summary["window"]["spec"] = "summary_every 10"
        self.candidate["window"].update(spec="summary_every 30", first_present=700)
        report = performance_compare.compare(self.baseline, self.candidate)
        self.assertEqual(set(report["configuration_differences"]), {"window.spec"})
        self.candidate["window"]["spec"] = "seconds 10:10"
        report = performance_compare.compare(self.baseline, self.candidate)
        self.assertEqual(set(report["configuration_differences"]), {"window.spec"})

    def test_malformed_periodic_spec_keeps_first_present_check(self):
        for summary in (self.baseline, self.candidate):
            summary["window"]["spec"] = "summary_every ten"
        self.candidate["window"]["first_present"] = 700
        report = performance_compare.compare(self.baseline, self.candidate)
        self.assertEqual(set(report["configuration_differences"]), {"window.first_present"})

    def test_unknown_window_syntax_keeps_first_present_check(self):
        for summary in (self.baseline, self.candidate):
            summary["window"]["spec"] = "seconds unknown"
        self.candidate["window"]["first_present"] = 700
        report = performance_compare.compare(self.baseline, self.candidate)
        self.assertEqual(set(report["configuration_differences"]), {"window.first_present"})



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
        with patch.object(performance_compare.sys, "stdout", out), patch.object(performance_compare.sys, "stderr", err):
            try:
                performance_compare.main([])
            except SystemExit:
                pass
        self.assertEqual(out.encoding, "utf-8")
        self.assertEqual(out.errors, "backslashreplace")
        self.assertEqual(err.encoding, "utf-8")
        self.assertEqual(err.errors, "backslashreplace")


class GraphicsTrackComparisonTests(unittest.TestCase):
    def test_graphics_track_rates_are_compared_per_present(self):
        before, after = copy.deepcopy(SUMMARY), copy.deepcopy(SUMMARY)
        before["graphics_track"] = {"Graphics.RenderPass": 8, "Graphics.RenderPass.Continued": 40,
                                    "Graphics.Barrier.draw": 80, "Graphics.BarrierMerged.draw": 16,
                                    "Graphics.Copy": 4, "Graphics.Copy.bytes": 4 * 1024 * 1024}
        after["graphics_track"] = {"Graphics.RenderPass": 12, "Graphics.RenderPass.Continued": 20,
                                   "Graphics.Barrier.draw": 120, "Graphics.BarrierMerged.draw": 0,
                                   "Graphics.Copy": 6, "Graphics.Copy.bytes": 2 * 1024 * 1024}
        report = performance_compare.compare(before, after)
        self.assertEqual(report["graphics_track"]["render_passes"],
                         {"baseline": 2.0, "candidate": 3.0, "change": 1.0, "change_pct": 50.0})
        self.assertEqual(report["graphics_track"]["continued_draws"],
                         {"baseline": 10.0, "candidate": 5.0, "change": -5.0, "change_pct": -50.0})
        self.assertEqual(report["graphics_track"]["barriers"],
                         {"baseline": 20.0, "candidate": 30.0, "change": 10.0, "change_pct": 50.0})
        self.assertEqual(report["graphics_track"]["merged_barriers"],
                         {"baseline": 4.0, "candidate": 0.0, "change": -4.0, "change_pct": -100.0})
        self.assertEqual(report["graphics_track"]["copies"],
                         {"baseline": 1.0, "candidate": 1.5, "change": 0.5, "change_pct": 50.0})
        self.assertEqual(report["graphics_track"]["copy_mib"]["baseline"], 1.0)
        self.assertEqual(report["graphics_track"]["copy_mib"]["candidate"], 0.5)
        text = performance_compare.markdown(report)
        self.assertIn("Graphics track (per present)", text)
        self.assertIn("| render passes | 2.000 | 3.000 | +1.000 | +50.000 |", text)

    def test_missing_graphics_track_is_unknown_not_zero(self):
        before, after = copy.deepcopy(SUMMARY), copy.deepcopy(SUMMARY)
        after["graphics_track"] = {"Graphics.RenderPass": 4}
        report = performance_compare.compare(before, after)
        self.assertIsNone(report["graphics_track"]["render_passes"]["baseline"])
        self.assertIsNone(report["graphics_track"]["render_passes"]["change"])
        self.assertIn("unknown, not zero", " ".join(report["notes"]))

    def test_absent_graphics_track_adds_no_note_or_table(self):
        before, after = copy.deepcopy(SUMMARY), copy.deepcopy(SUMMARY)
        report = performance_compare.compare(before, after)
        self.assertIsNone(report["graphics_track"]["render_passes"]["baseline"])
        self.assertNotIn("Graphics track (per present)", performance_compare.markdown(report))
        self.assertNotIn("unknown, not zero", " ".join(report["notes"]))

    def test_invalid_graphics_track_is_rejected(self):
        with self.assertRaises(ValueError):
            performance_compare.validate(dict(SUMMARY, graphics_track={"bad": -1}))


class UniqueJsonObjectTests(unittest.TestCase):
    def test_nested_objects_are_each_checked(self):
        text = '{"a": {"x": 1}, "b": {"x": 2}}'
        self.assertEqual(json.loads(text, object_pairs_hook=performance_compare.unique_json_object), {"a": {"x": 1}, "b": {"x": 2}})

    def test_duplicate_field_names_the_field(self):
        with self.assertRaisesRegex(ValueError, "duplicate JSON field: 'x'"):
            json.loads('{"a": {"x": 1, "x": 2}}', object_pairs_hook=performance_compare.unique_json_object)


class GraphicsMetricsTests(unittest.TestCase):
    def test_missing_track_gives_none_for_every_label(self):
        metrics = performance_compare.graphics_metrics({"presents": 4})
        self.assertEqual(set(metrics), set(performance_compare.GRAPHICS_LABELS))
        self.assertTrue(all(value is None for value in metrics.values()))

    def test_counters_are_per_present_rates(self):
        track = {"Graphics.RenderPass": 4, "Graphics.RenderPass.Continued": 2, "Graphics.Barrier.A": 2, "Graphics.Barrier.B": 4,
                 "Graphics.BarrierMerged.A": 6, "Graphics.Copy": 1, "Graphics.Copy.bytes": 4 * 1024 * 1024}
        metrics = performance_compare.graphics_metrics({"presents": 2, "graphics_track": track})
        self.assertEqual(metrics, {"render_passes": 2, "continued_draws": 1, "barriers": 3, "merged_barriers": 3, "copies": 0.5, "copy_mib": 2})

    def test_absent_counters_count_as_zero(self):
        metrics = performance_compare.graphics_metrics({"presents": 1, "graphics_track": {}})
        self.assertEqual(set(metrics.values()), {0})

    def test_unrepresentable_rate_is_refused(self):
        with self.assertRaisesRegex(ValueError, "outside the finite numeric range"):
            performance_compare.graphics_metrics({"presents": 1, "graphics_track": {"Graphics.Copy": 10 ** 400}})

class CompareHelperTests(unittest.TestCase):
    def test_delta_gives_absolute_and_percentage_change(self):
        self.assertEqual(performance_compare.delta(100, 150), {'baseline': 100, 'candidate': 150, 'change': 50, 'change_pct': 50.0})
        self.assertIsNone(performance_compare.delta(None, 5)['change'])
        self.assertIsNone(performance_compare.delta(0, 5)['change_pct'])

    def test_delta_refuses_an_overflowing_difference(self):
        with self.assertRaisesRegex(ValueError, 'finite numeric range'):
            performance_compare.delta(1e308, -1e308)

    def test_number_accepts_finite_non_negative_numbers_only(self):
        self.assertEqual(performance_compare.number(3, 'x'), 3)
        for value in (-1, True, float('nan')):
            with self.subTest(value=value), self.assertRaisesRegex(ValueError, 'x must be'):
                performance_compare.number(value, 'x')

    def test_unique_json_object_refuses_a_duplicate_field(self):
        self.assertEqual(performance_compare.unique_json_object([('a', 1), ('b', 2)]), {'a': 1, 'b': 2})
        with self.assertRaisesRegex(ValueError, 'duplicate JSON field'):
            performance_compare.unique_json_object([('a', 1), ('a', 2)])

    def test_cell_escapes_table_characters_and_line_breaks(self):
        self.assertEqual(performance_compare.cell('a|b'), 'a&#124;b')
        self.assertEqual(performance_compare.cell('<x> & y'), '&lt;x&gt; &amp; y')
        self.assertEqual(performance_compare.cell('x\ny'), 'x y')
        self.assertEqual(performance_compare.cell(1.5), '1.5')


def write_bmp(path, width, height, rgb_rows, *, bpp=24, top_down=False):
    row_stride = ((width * bpp + 31) // 32) * 4
    pixel_bytes = bytearray(row_stride * height)
    bpp_bytes = bpp // 8
    for y in range(height):
        src = rgb_rows[y]
        dst_row = y if top_down else (height - 1 - y)
        base = dst_row * row_stride
        for x in range(width):
            r, g, b = src[x * 3], src[x * 3 + 1], src[x * 3 + 2]
            pos = base + x * bpp_bytes
            pixel_bytes[pos] = b
            pixel_bytes[pos + 1] = g
            pixel_bytes[pos + 2] = r
            if bpp == 32:
                pixel_bytes[pos + 3] = 255
    file_size = 54 + len(pixel_bytes)
    header = struct.pack("<2sIHHI", b"BM", file_size, 0, 0, 54)
    raw_h = -height if top_down else height
    dib = struct.pack("<IiiHHIIIIII", 40, width, raw_h, 1, bpp, 0, len(pixel_bytes), 2835, 2835, 0, 0)
    Path(path).write_bytes(header + dib + pixel_bytes)


def write_ppm(path, width, height, rgb_bytes):
    header = f"P6\n# synthetic frame\n{width} {height}\n255\n".encode("ascii")
    Path(path).write_bytes(header + rgb_bytes)


class FrameIntervalSummaryTests(unittest.TestCase):
    def test_one_pct_low_reports_the_samples_it_averages(self):
        for count, samples in ((100, 1), (101, 2)):
            with self.subTest(count=count):
                intervals = [10.0] * (count - samples) + [40.0, 60.0][-samples:]
                summary = performance_compare.summarize_frame_intervals(intervals)
                self.assertEqual(summary["one_pct_low_samples"], samples)
                slowest = sorted(intervals)[-samples:]
                self.assertAlmostEqual(summary["one_pct_low_fps"], 1000.0 / (sum(slowest) / samples))
    def test_cpu_per_present_reports_process_and_named_threads(self):
        baseline = dict(copy.deepcopy(SUMMARY), process_cpu_ms_per_present=12.0,
                        thread_cpu_ms_per_present={"presenter": 3.0, "queue worker 0x0": 4.0})
        candidate = dict(copy.deepcopy(SUMMARY), process_cpu_ms_per_present=9.0,
                         thread_cpu_ms_per_present={"presenter": 0.0})
        report = performance_compare.compare(baseline, candidate)
        cpu = report["cpu_ms_per_present"]
        self.assertEqual((cpu["process"]["change"], cpu["process"]["change_pct"]), (-3.0, -25.0))
        self.assertEqual((cpu["threads"]["presenter"]["change"], cpu["threads"]["presenter"]["change_pct"]), (-3.0, -100.0))
        self.assertEqual(cpu["threads"]["presenter"]["candidate"], 0.0)
        self.assertIsNone(cpu["threads"]["queue worker 0x0"]["change"])
        rendered = performance_compare.markdown(report)
        self.assertIn("## CPU time per present (ms)", rendered)
        self.assertIn("| process | 12.000 | 9.000 | -3.000 | -25.000 |", rendered)
        plain = performance_compare.compare(copy.deepcopy(SUMMARY), copy.deepcopy(SUMMARY))
        self.assertNotIn("cpu_ms_per_present", plain)
        self.assertNotIn("CPU time per present", performance_compare.markdown(plain))
        with self.assertRaisesRegex(ValueError, "thread_cpu_ms_per_present.presenter must be a finite, non-negative number"):
            performance_compare.validate(dict(baseline, thread_cpu_ms_per_present={"presenter": -1.0}))
        performance_compare.validate(baseline)

    def test_summarize_tails_one_pct_low_and_hitches(self):
        intervals = [16.0] * 196 + [40.0, 55.0, 120.0, 200.0]
        summary = performance_compare.summarize_frame_intervals(intervals)
        self.assertEqual(summary["count"], 200)
        self.assertEqual(summary["p50_ms"], 16.0)
        self.assertEqual(summary["p90_ms"], 16.0)
        self.assertEqual(summary["p95_ms"], 16.0)
        self.assertEqual(summary["p99_ms"], 55.0)
        self.assertEqual(summary["p99_9_ms"], 200.0)
        self.assertEqual(summary["max_ms"], 200.0)
        self.assertAlmostEqual(summary["one_pct_low_fps"], 1000.0 / 160.0)
        self.assertEqual(summary["hitches_50ms"], 3)
        self.assertEqual(summary["hitches_100ms"], 2)
        minutes = summary["total_ms"] / 60000.0
        self.assertAlmostEqual(summary["hitches_50ms_per_min"], 3.0 / minutes)
        self.assertAlmostEqual(summary["hitches_100ms_per_min"], 2.0 / minutes)

    def test_p99_9_uses_exact_integer_rank(self):
        intervals = [float(i) for i in range(1, 1001)]
        summary = performance_compare.summarize_frame_intervals(intervals)
        self.assertEqual(summary["p99_9_ms"], 999.0)
        self.assertEqual(summary["max_ms"], 1000.0)

    def test_load_and_compare_frame_intervals_formats(self):
        with tempfile.TemporaryDirectory() as directory:
            base_path = Path(directory) / "base.json"
            cand_path = Path(directory) / "cand.txt"
            base_path.write_text(json.dumps({"intervals_ms": [20.0] * 99 + [100.0]}), encoding="utf-8")
            cand_path.write_text("# comment\n10.0, 10.0\n" + "\n".join(["10.0"] * 98) + "\n", encoding="utf-8")
            base_ms = performance_compare.load_frame_intervals(base_path)
            cand_ms = performance_compare.load_frame_intervals(cand_path)
            compared = performance_compare.compare_frame_intervals(base_ms, cand_ms)
            self.assertEqual(compared["deltas"]["hitches_100ms"]["change"], -1)
            self.assertGreater(compared["deltas"]["one_pct_low_fps"]["change"], 0.0)

    def test_load_frame_timing_log_and_jsonl_records(self):
        with tempfile.TemporaryDirectory() as directory:
            timing_log = Path(directory) / "frame-timing.log"
            timing_log.write_text(
                "[FrameTiming] frame=1 submissions=1:1 output=1 gpu_busy_ms=4.000\n"
                "[FrameTiming] frame=2 submissions=2:2 output=1 flip_interval_ms=16.500 gpu_busy_ms=4.200\n"
                "[FrameTiming] frame=3 submissions=3:3 output=1 flip_interval_ms=33.250 gpu_busy_ms=5.000\n",
                encoding="utf-8",
            )
            self.assertEqual(performance_compare.load_frame_intervals(timing_log), [16.5, 33.25])

            one_jsonl = Path(directory) / "one.jsonl"
            one_jsonl.write_text('{"frame_ms": 16.6}\n', encoding="utf-8")
            self.assertEqual(performance_compare.load_frame_intervals(one_jsonl), [16.6])

            many_jsonl = Path(directory) / "many.jsonl"
            many_jsonl.write_text('{"frame_ms": 16.6}\n{"frame_ms": 33.2}\n', encoding="utf-8")
            self.assertEqual(performance_compare.load_frame_intervals(many_jsonl), [16.6, 33.2])

            replay_json = Path(directory) / "replay.json"
            replay_json.write_text(json.dumps({"frame_ms": {"each": [16.0, 17.0, 20.0]}}), encoding="utf-8")
            self.assertEqual(performance_compare.load_frame_intervals(replay_json), [16.0, 17.0, 20.0])

            quoted_jsonl = Path(directory) / "quoted.jsonl"
            quoted_jsonl.write_text(
                '{"frame_ms": 16.0, "log": "[FrameTiming] frame=9 flip_interval_ms=160.0"}\n'
                '{"frame_ms": 18.0}\n',
                encoding="utf-8",
            )
            self.assertEqual(performance_compare.load_frame_intervals(quoted_jsonl), [16.0, 18.0])

            quoted_array = Path(directory) / "quoted.json"
            quoted_array.write_text(json.dumps([{"frame_ms": 16.0, "log": "[FrameTiming] flip_interval_ms=160.0"}]),
                                    encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "interval\\[0\\] must be a number"):
                performance_compare.load_frame_intervals(quoted_array)

            prefixed_log = Path(directory) / "prefixed.log"
            prefixed_log.write_text("stderr: [FrameTiming] frame=1 flip_interval_ms=16.500\n", encoding="utf-8")
            self.assertEqual(performance_compare.load_frame_intervals(prefixed_log), [16.5])

    def test_frame_timing_interval_tokens_must_be_complete_and_unique(self):
        with tempfile.TemporaryDirectory() as directory:
            def load(text):
                path = Path(directory) / "frame-timing.log"
                path.write_text(text, encoding="utf-8")
                return performance_compare.load_frame_intervals(path)

            self.assertEqual(load("[FrameTiming] frame=1 output=1\n"
                                  "[FrameTiming] frame=2 flip_interval_ms=16.5\n"), [16.5])
            for token in ("120e", "120ms", "n/a", "0", "-4", "1e400"):
                with self.subTest(token=token), self.assertRaisesRegex(ValueError, rf":2: invalid flip_interval_ms '{re.escape(token)}'"):
                    load("[FrameTiming] frame=1 output=1\n"
                         f"[FrameTiming] frame=2 flip_interval_ms={token} gpu_busy_ms=4.0\n")
            with self.assertRaisesRegex(ValueError, ":1: more than one flip_interval_ms field"):
                load("[FrameTiming] frame=1 flip_interval_ms=16.5 flip_interval_ms=16.5\n")

    def test_unterminated_last_frame_timing_record_is_skipped(self):
        complete = ("[FrameTiming] frame=1 output=1\n"
                    "[FrameTiming] frame=2 flip_interval_ms=16.667 gpu_busy_ms=4.000\n")
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "frame-timing.log"
            for tail in ("[FrameTiming] frame=3 flip_interval_ms=1", "[FrameTiming] frame=3 flip_interval_ms=",
                         "[FrameTi"):
                path.write_text(complete + tail, encoding="utf-8")
                errors = io.StringIO()
                with self.subTest(tail=tail), patch("sys.stderr", errors):
                    self.assertEqual(performance_compare.load_frame_intervals(path), [16.667])
                    self.assertEqual(errors.getvalue(),
                                     f"warning: {path}:3: skipped unterminated frame timing record\n")

    def test_terminated_and_json_records_are_kept_with_an_unterminated_end(self):
        cases = (("[FrameTiming] flip_interval_ms=16.667\n  ", [16.667], None),
                 ('{"frame_ms": 16}\n{"frame_ms": 99, "log": "[FrameTiming] x"}', [16.0, 99.0], None),
                 ("\n\n[FrameTiming] flip_interval_ms=16.667\n[FrameTiming] flip_interval_ms=1", [16.667], 4),
                 ("16\n# [FrameTiming] end", [16.0], None))
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "frame-timing.log"
            for text, intervals, skipped in cases:
                path.write_text(text, encoding="utf-8")
                errors = io.StringIO()
                with self.subTest(text=text), patch("sys.stderr", errors):
                    self.assertEqual(performance_compare.load_frame_intervals(path), intervals)
                    expected = f"warning: {path}:{skipped}: skipped unterminated frame timing record\n" if skipped else ""
                    self.assertEqual(errors.getvalue(), expected)

    def test_marker_mentioned_outside_a_timing_record_does_not_hide_a_broken_end(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "frame-timing.log"
            for first in ('{"frame_ms": 16, "log": "[FrameTiming] x"}', "# [FrameTiming] x\n16"):
                path.write_text(first + "\n[", encoding="utf-8")
                with self.subTest(first=first), self.assertRaisesRegex(ValueError, r"invalid number '\['"):
                    performance_compare.load_frame_intervals(path)

    def test_frame_interval_diagnostics_use_physical_line_numbers(self):
        cases = (
            ("bad", "invalid number 'bad'", ""),
            ('{"ms":}', "Expecting value", ""),
            ("[FrameTiming] flip_interval_ms=bad", "invalid flip_interval_ms 'bad'",
             "[FrameTiming] flip_interval_ms="),
        )
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "after.log"
            for malformed, message, tail in cases:
                path.write_text(f"\n\n\n\n16\n{malformed}\n{tail}", encoding="utf-8")
                errors = io.StringIO()
                with self.subTest(malformed=malformed), patch("sys.stderr", errors):
                    with self.assertRaisesRegex(ValueError, message) as raised:
                        performance_compare.load_frame_intervals(path)
                    self.assertTrue(str(raised.exception).startswith(f"{path}:6: "), str(raised.exception))
                    warning = f"warning: {path}:7: skipped unterminated frame timing record\n"
                    self.assertEqual(errors.getvalue(), warning if tail else "")

    def test_interval_validation_reports_physical_line_and_index(self):
        cases = (
            ("\n\n16\n-1\n", 4, "interval[1] must be finite and positive"),
            ('\n\n{"ms":16}\n{"ms":false}\n', 4, "interval[1] must be a number"),
            ("16\f0\n", 1, "interval[1] must be finite and positive"),
            ('{"ms":16}\n{"ms":' + '9' * 400 + '}\n', 2, "interval[1] must be finite and positive"),
            ('{"ms":16}\u2028{"ms":false}\n', 1, "interval[1] must be a number"),
            ("[\n16,\n0\n]", None, "interval[1] must be finite and positive"),
            ('{"frame_ms":{"each":[0,-1]}}', None,
             "interval[1] must be finite and non-negative"),
        )
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "intervals.log"
            for text, line, message in cases:
                with self.subTest(text=text):
                    path.write_bytes(text.encode("utf-8"))
                    with self.assertRaises(ValueError) as raised:
                        performance_compare.load_frame_intervals(path)
                    location = f"{path}:{line}" if line is not None else str(path)
                    self.assertEqual(str(raised.exception), f"{location}: {message}")

            path.write_bytes(b'{"frame_ms":{"each":[0,16]}}')
            self.assertEqual(performance_compare.load_frame_intervals(path), [0.0, 16.0])

    def test_row_separators_do_not_advance_physical_line_numbers(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "intervals.log"
            for separator in ("\f", "\u0085", "\u2028", "\u2029"):
                with self.subTest(separator=separator):
                    path.write_bytes(f"{separator}16\nbad\n".encode("utf-8"))
                    with self.assertRaises(ValueError) as raised:
                        performance_compare.load_frame_intervals(path)
                    self.assertEqual(str(raised.exception), f"{path}:2: invalid number 'bad'")

                    text = (f'{{"ms":16}}{separator}{{"ms":17}}\r\n'
                            "[FrameTiming] flip_interval_ms=1")
                    path.write_bytes(text.encode("utf-8"))
                    errors = io.StringIO()
                    with patch("sys.stderr", errors):
                        self.assertEqual(performance_compare.load_frame_intervals(path),
                                         [16.0, 17.0])
                    self.assertEqual(
                        errors.getvalue(),
                        f"warning: {path}:2: skipped unterminated frame timing record\n",
                    )

    def test_frame_output_handle_requires_identifiable_timing_samples(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "intervals"
            path.write_text("[FrameTiming] output=4294967295 flip_interval_ms=16\n"
                            "[FrameTiming] output=4294967295 flip_interval_ms=100", encoding="utf-8")
            with patch.object(sys, "stderr", new_callable=io.StringIO) as errors:
                self.assertEqual(performance_compare.load_frame_intervals(path, output_handle=4294967295), [16])
            self.assertIn(":2: skipped unterminated frame timing record", errors.getvalue())
            for data in ("[16]", '{"ms":16}', '{"ms":16}\n{"ms":18}', "16 18"):
                path.write_text(data, encoding="utf-8")
                with self.subTest(data=data), self.assertRaisesRegex(ValueError, "requires a frame timing log"):
                    performance_compare.load_frame_intervals(path, output_handle=1)
            for fields in ("output=1 output=2", "output=1x", "output=4294967296"):
                path.write_text(f"# timing\n[FrameTiming] {fields} flip_interval_ms=16\n", encoding="utf-8")
                with self.subTest(fields=fields), self.assertRaisesRegex(ValueError, ":2: invalid frame timing output"):
                    performance_compare.load_frame_intervals(path, output_handle=1)

    def test_invalid_frame_intervals_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            empty_path = Path(directory) / "empty.txt"
            bad_path = Path(directory) / "bad.json"
            empty_path.write_text(" \n", encoding="utf-8")
            bad_path.write_text("[16.0, -1.0]", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "empty"):
                performance_compare.load_frame_intervals(empty_path)
            with self.assertRaisesRegex(ValueError, "finite and positive"):
                performance_compare.load_frame_intervals(bad_path)


class VisualTripletTests(unittest.TestCase):
    def test_load_rgb_image_supports_bmp24_bmp32_and_ppm(self):
        with tempfile.TemporaryDirectory() as directory:
            rows = [bytes([x * 30, y * 40, (x + y) * 20] * 1) for y in range(2) for x in range(3)]
            flat_rows = [b"".join(rows[y * 3:(y + 1) * 3]) for y in range(2)]
            raw = b"".join(flat_rows)
            p24 = Path(directory) / "a24.bmp"
            p32 = Path(directory) / "a32.bmp"
            ppm = Path(directory) / "a.ppm"
            write_bmp(p24, 3, 2, flat_rows, bpp=24, top_down=False)
            write_bmp(p32, 3, 2, flat_rows, bpp=32, top_down=True)
            write_ppm(ppm, 3, 2, raw)
            for p in (p24, p32, ppm):
                self.assertEqual(performance_compare.load_rgb_image(p), (3, 2, raw))

    def test_bmp_pixel_data_may_not_start_inside_the_header(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "one.bmp"
            write_bmp(path, 1, 1, [bytes([255, 255, 255])], bpp=24, top_down=False)
            data = bytearray(path.read_bytes())
            struct.pack_into("<I", data, 10, 50)
            path.write_bytes(bytes(data))
            with self.assertRaisesRegex(ValueError, "starts inside the 54-byte header"):
                performance_compare.load_rgb_image(path)
            gapped = bytes(data[:54]) + bytes(4) + bytes(data[54:])
            gapped = bytearray(gapped)
            struct.pack_into("<I", gapped, 10, 58)
            path.write_bytes(bytes(gapped))
            self.assertEqual(performance_compare.load_rgb_image(path), (1, 1, bytes([255, 255, 255])))

    def test_cli_refuses_bmp_offset_inside_header_with_exit_two(self):
        with tempfile.TemporaryDirectory() as directory:
            before = Path(directory) / "before.jsonl"
            after = Path(directory) / "after.jsonl"
            for p in (before, after):
                p.write_text(json.dumps(SUMMARY) + "\n", encoding="utf-8")
            white = Path(directory) / "white.bmp"
            black = Path(directory) / "black.bmp"
            write_bmp(white, 1, 1, [bytes([255, 255, 255])], bpp=24, top_down=False)
            write_bmp(black, 1, 1, [bytes([0, 0, 0])], bpp=24, top_down=False)
            bad = Path(directory) / "bad.bmp"
            data = bytearray(white.read_bytes())
            struct.pack_into("<I", data, 10, 50)
            bad.write_bytes(bytes(data))
            run = subprocess.run([sys.executable, str(Path(performance_compare.__file__)), str(before), str(after),
                                  "--visual-triplet", str(black), str(black), str(bad), "--json"],
                                 capture_output=True, text=True, encoding="utf-8", timeout=5)
            self.assertEqual(run.returncode, 2)
            self.assertIn("starts inside the 54-byte header", run.stderr)
            self.assertNotIn("Traceback", run.stderr)
            self.assertEqual(run.stdout, "")

    def test_localized_tile_regression_is_caught_by_triplet_gate(self):
        with tempfile.TemporaryDirectory() as directory:
            w, h = 64, 64
            base = bytearray(w * h * 3)
            for i in range(0, len(base), 3):
                base[i:i + 3] = b"\x20\x40\x60"
            a = bytes(base)
            a2 = bytearray(base)
            a2[0:3] = b"\x21\x40\x60"
            b = bytearray(base)
            for y in range(16, 32):
                for x in range(32, 48):
                    idx = (y * w + x) * 3
                    b[idx:idx + 3] = b"\xf0\xf0\xf0"
            pa, pa2, pb = (Path(directory) / n for n in ("a.ppm", "a2.ppm", "b.ppm"))
            write_ppm(pa, w, h, a)
            write_ppm(pa2, w, h, bytes(a2))
            write_ppm(pb, w, h, bytes(b))

            pass_res = performance_compare.evaluate_visual_triplet(pa, pa2, pa2, tile_size=16)
            self.assertTrue(pass_res["passed"])
            fail_res = performance_compare.evaluate_visual_triplet(pa, pa2, pb, tile_size=16)
            self.assertFalse(fail_res["passed"])
            self.assertEqual(fail_res["candidate_diff"]["worst_tile_xy"], [2, 1])
            self.assertGreater(fail_res["candidate_diff"]["max_tile_mean_abs_diff"], 100.0)
            self.assertTrue(math.isfinite(fail_res["candidate_diff"]["psnr_db"]))

    def test_cli_optional_flags_emit_sections_only_when_requested(self):
        with tempfile.TemporaryDirectory() as directory:
            before = Path(directory) / "before.jsonl"
            after = Path(directory) / "after.jsonl"
            ib = Path(directory) / "base.txt"
            ic = Path(directory) / "cand.txt"
            pa, pa2, pb = (Path(directory) / n for n in ("a.ppm", "a2.ppm", "b.ppm"))
            for p in (before, after):
                p.write_text(json.dumps(SUMMARY) + "\n", encoding="utf-8")
            ib.write_text("20.0\n20.0\n60.0\n", encoding="utf-8")
            ic.write_text("15.0\n15.0\n20.0\n", encoding="utf-8")
            raw = b"\x10\x20\x30" * (16 * 16)
            for p in (pa, pa2, pb):
                write_ppm(p, 16, 16, raw)

            plain = subprocess.run([sys.executable, str(Path(performance_compare.__file__)), str(before), str(after), "--json"],
                                   capture_output=True, text=True, encoding="utf-8", timeout=5)
            self.assertEqual(plain.returncode, 0, plain.stderr)
            plain_json = json.loads(plain.stdout)
            self.assertNotIn("frame_intervals", plain_json)
            self.assertNotIn("visual_triplet", plain_json)

            with_json = subprocess.run(
                [sys.executable, str(Path(performance_compare.__file__)), str(before), str(after),
                 "--frame-intervals-base", str(ib), "--frame-intervals-candidate", str(ic),
                 "--visual-triplet", str(pa), str(pa2), str(pb), "--tile-size", "16", "--json"],
                capture_output=True, text=True, encoding="utf-8", timeout=5,
            )
            self.assertEqual(with_json.returncode, 0, with_json.stderr)
            parsed = json.loads(with_json.stdout)
            self.assertIn("frame_intervals", parsed)
            self.assertTrue(parsed["visual_triplet"]["passed"])
            self.assertNotIn("tile_means", parsed["visual_triplet"]["baseline_noise"])
            self.assertNotIn("tile_means", parsed["visual_triplet"]["candidate_diff"])

            with_md = subprocess.run(
                [sys.executable, str(Path(performance_compare.__file__)), str(before), str(after),
                 "--frame-intervals-base", str(ib), "--frame-intervals-candidate", str(ic),
                 "--visual-triplet", str(pa), str(pa2), str(pb)],
                capture_output=True, text=True, encoding="utf-8", timeout=5,
            )
            self.assertEqual(with_md.returncode, 0, with_md.stderr)
            self.assertIn("## Frame interval tails & hitches", with_md.stdout)
            self.assertIn("## Visual triplet gate", with_md.stdout)

    def test_noisy_tile_does_not_hide_regression_in_another_tile_and_cli_exits_nonzero(self):
        with tempfile.TemporaryDirectory() as directory:
            w, h = 32, 16
            a = bytearray(b"\x20\x20\x20" * (w * h))
            a2 = bytearray(a)
            b = bytearray(a)
            for y in range(16):
                for x in range(16):
                    idx = (y * w + x) * 3
                    a2[idx:idx + 3] = b"\x80\x80\x80"
            for y in range(16):
                for x in range(16, 32):
                    idx = (y * w + x) * 3
                    b[idx:idx + 3] = b"\x40\x40\x40"
            pa, pa2, pb = (Path(directory) / n for n in ("a.ppm", "a2.ppm", "b.ppm"))
            write_ppm(pa, w, h, bytes(a))
            write_ppm(pa2, w, h, bytes(a2))
            write_ppm(pb, w, h, bytes(b))
            res = performance_compare.evaluate_visual_triplet(pa, pa2, pb, tile_size=16)
            self.assertFalse(res["passed"])
            self.assertEqual(res["failed_tile_xy"], [1, 0])

            before = Path(directory) / "before.jsonl"
            after = Path(directory) / "after.jsonl"
            for p in (before, after):
                p.write_text(json.dumps(SUMMARY) + "\n", encoding="utf-8")
            cli = subprocess.run(
                [sys.executable, str(Path(performance_compare.__file__)), str(before), str(after),
                 "--visual-triplet", str(pa), str(pa2), str(pb), "--tile-size", "16"],
                capture_output=True, text=True, encoding="utf-8", timeout=5,
            )
            self.assertEqual(cli.returncode, 1, cli.stderr)
            self.assertIn("Verdict: **FAIL**", cli.stdout)
            self.assertIn("failed tile (1, 0) diff `32.000` > `1.000`", cli.stdout)


class GraphicsEmptyTests(unittest.TestCase):
    def test_graphics_metrics_without_a_track_has_every_label_empty(self):
        metrics = performance_compare.graphics_metrics({'graphics_track': None})
        self.assertEqual(set(metrics), set(performance_compare.GRAPHICS_LABELS))
        self.assertTrue(all(value is None for value in metrics.values()))


class ClosedPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            before = Path(directory) / "before.jsonl"
            after = Path(directory) / "after.jsonl"
            line = json.dumps(SUMMARY) + "\n"
            before.write_text(line, encoding="utf-8")
            after.write_text(line, encoding="utf-8")
            for options in ([], ["--json"]):
                with self.subTest(options=options):
                    read_fd, write_fd = os.pipe()
                    os.close(read_fd)
                    try:
                        result = subprocess.run([sys.executable, str(Path(performance_compare.__file__)),
                                                 str(before), str(after), *options],
                                                stdout=write_fd, stderr=subprocess.PIPE)
                    finally:
                        os.close(write_fd)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(result.stderr, b"")

    def test_write_stdout_ignores_absent_stdout(self):
        original = performance_compare.sys.stdout
        try:
            performance_compare.sys.stdout = None
            performance_compare.write_stdout("output")
        finally:
            performance_compare.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = performance_compare.sys.stdout
        try:
            broken = BrokenPipe()
            performance_compare.sys.stdout = broken
            with patch.object(performance_compare.os, "open", side_effect=OSError(24, "too many open files")):
                performance_compare.write_stdout("output")
            self.assertIsNot(performance_compare.sys.stdout, broken)
            performance_compare.sys.stdout.flush()
        finally:
            performance_compare.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = performance_compare.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            performance_compare.sys.stdout = broken
            with patch.object(performance_compare.os, "open", return_value=devnull), \
                    patch.object(performance_compare.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                performance_compare.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(performance_compare.sys.stdout, broken)
            performance_compare.sys.stdout.flush()
        finally:
            performance_compare.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
