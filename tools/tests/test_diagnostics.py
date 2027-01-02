import errno
import gzip
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

from test_trace_digest import EVENTS, SUMMARY, interval_line
import diagnostic_engine as engine


TOOLS = Path(__file__).resolve().parents[1]
CLI = TOOLS / "diagnostics.py"
FIXTURES = TOOLS.parent / "docs/run-report-fixtures"


class DiagnosticsTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.folder = Path(directory.name).resolve() / "tracé folder"
        self.folder.mkdir()
        self.trace = self.folder / SUMMARY["trace"]
        self.trace.write_bytes(gzip.compress(json.dumps({"traceEvents": EVENTS, "future": 42}).encode()))

    def cli(self, *args, code=0):
        result = subprocess.run([sys.executable, str(CLI), *map(str, args), "--json"], capture_output=True, timeout=60)
        self.assertEqual(result.returncode, code, (result.stdout[:800], result.stderr))
        self.assertEqual(result.stderr, b"")
        doc = json.loads(result.stdout, parse_constant=self.fail)
        self.assertEqual(doc["schema_version"], 1)
        return doc

    def test_capabilities(self):
        self.assertIn("capture", self.cli("capabilities")["commands"])
        with mock.patch("importlib.util.find_spec", return_value=None):
            self.assertIn("gui", engine.capabilities()["unavailable"])
        self.assertIn("tools", self.cli("list", "--additional"))

    def test_readiness(self):
        out = self.folder / "unused"
        args = ["readiness", "--exe", sys.executable, "--timeout", "1", "--output", out]
        self.assertTrue(self.cli(*args)["warnings"])
        self.assertFalse(out.exists())
        out.mkdir()
        self.cli(*args, code=3)
        self.assertTrue(self.cli("guide", "performance", "--input", self.trace)["coverage_advice"])

    def test_guide_workflows(self):
        import diagnostics
        topics = self.cli("guide", "--compact")["topics"]
        self.assertEqual(sorted(topics), sorted(self.cli("capabilities")["guide_topics"]))
        full = self.cli("guide", "--full")["workflows"]
        self.assertEqual(topics.keys(), full.keys())
        for topic, workflow in full.items():
            self.assertEqual(workflow["question"], topics[topic])
            for step in workflow["steps"]:
                self.assertIn(diagnostics.arguments(step).command, ("summary", "findings", "analyze", "compare"))
        self.cli("guide", "unknown", code=2)
        self.cli("guide", "--against", self.trace, code=2)
        self.cli("guide", "crash", "--full", code=2)

    def test_guide_evidence(self):
        report = FIXTURES / "stop-missing-function.json"
        data = json.loads(report.read_text(encoding="utf8"))
        data["stop"]["message"] = "untrusted command"
        source = self.folder / "unknown & input.json"
        source.write_text(json.dumps(data), encoding="utf8")
        plan = self.cli("guide", "--input", source, "--top", "1")
        self.assertIn("missing-function", plan["suggested_topics"])
        self.assertNotIn("untrusted command", str(plan))
        self.assertNotIn(source.name, str(plan))
        self.assertEqual(plan["findings_omitted"], 1)
        args = [source if x == "INPUT" else x for x in plan["inspect_finding"]]
        self.assertEqual(self.cli(*args)["findings"][0]["id"], plan["findings"][0]["id"])
        recovered = self.cli("guide", "--input", FIXTURES / "killed-recovered.json", code=7)
        self.assertEqual(recovered["suggested_topics"][0], "quality")
        pair = self.cli("guide", "--input", FIXTURES / "stop-none.json", "--against", report)
        self.assertEqual(pair["comparability"]["report"], "incomparable")
        self.cli("guide", "--input", self.trace, "--against", report, code=3)

    def test_guide_comparison_reports_candidate_warnings(self):
        complete = FIXTURES / "stop-none.json"
        recovered = FIXTURES / "killed-recovered.json"
        single = self.cli("guide", "compare", "--input", recovered, code=7)["coverage_advice"]
        self.assertEqual(len(single), 1)
        self.assertIn("recovered", single[0]["warning"])
        self.assertNotIn("side", single[0])
        for before, after, side in ((complete, recovered, "candidate"), (recovered, complete, "baseline")):
            plan = self.cli("guide", "--input", before, "--against", after, code=7)
            self.assertEqual(plan["coverage_advice"], [dict(single[0], side=side)])
            self.assertEqual(plan["advice_omitted"], 0)
            message = json.loads(recovered.read_text(encoding="utf8"))["stop"]["message"]
            self.assertNotIn(message, str(plan["workflows"]["compare"]["steps"]))
        limited = self.cli("guide", "--input", recovered, "--against", recovered, "--top", "1", code=7)
        self.assertEqual(limited["coverage_advice"], [dict(single[0], side="baseline")])
        self.assertEqual(limited["advice_omitted"], 1)

    def test_guide_limits(self):
        import diagnostics
        path = self.folder / "plan.json"
        guide = self.cli("guide", "performance", "--input", self.trace, "--output", path)
        self.assertEqual(guide, json.loads(path.read_text(encoding="utf8")))
        self.assertIn("gpu", guide["workflows"]["performance"]["unavailable"])
        self.cli("guide", "--output", path, code=3)
        self.cli("guide", "performance", "--budget-ms", "nan", code=2)
        opts = diagnostics.arguments(["guide", "performance", "--budget-ms", "16.667"])
        for available in (False, True):
            with mock.patch.object(engine, "available_budget", return_value=available):
                workflow = diagnostics.execute(opts)["workflows"]["performance"]
                self.assertEqual(any("--budget-ms" in args for args in workflow["steps"]), available)
                self.assertEqual("budget" in workflow["unavailable"], not available)

    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        broken = self.folder / "bad.json.gz"
        broken.write_bytes(gzip.compress(b"[]")[:10] + b"\x07" * 12)
        with tempfile.TemporaryDirectory() as directory:
            existing = Path(directory) / "existing.txt"
            existing.write_text("", encoding="utf-8")
            cases = [(name, [sys.executable, str(CLI), name], 0) for name in ("list", "capabilities", "discover", "doctor")]
            cases.append(("list --output existing", [sys.executable, str(CLI), "list", "--output", str(existing)], 3))
            cases.append(("analyze partial capture", [sys.executable, str(CLI), "analyze", str(self.folder)], 7))
            for name, command, status in cases:
                with self.subTest(command=name):
                    plain = subprocess.run(command, capture_output=True, timeout=60)
                    self.assertEqual(plain.returncode, status, plain.stderr)
                    read_fd, write_fd = os.pipe()
                    os.close(read_fd)
                    try:
                        result = subprocess.run(command, stdout=write_fd, stderr=subprocess.PIPE, timeout=60)
                    finally:
                        os.close(write_fd)
                    self.assertEqual(result.returncode, plain.returncode, result.stderr)
                    self.assertEqual(result.stderr, b"")
                    self.assertNotIn(b"Traceback", result.stderr)
    def test_partial_corrupt_capture(self):
        broken = self.folder / "bad.json.gz"
        broken.write_bytes(gzip.compress(b"[]")[:10] + b"\x07" * 12)
        report = self.cli("analyze", self.folder, code=7)
        self.assertEqual(report["artifacts"][0]["artifact"], self.trace.name)
        self.assertEqual(report["errors"][0]["artifact"], broken.name)

    def test_run_directory_with_recipe(self):
        directory = self.folder / "run"
        directory.mkdir()
        report = directory / "anyps5-report.json"
        report.write_bytes((FIXTURES / "stop-none.json").read_bytes())
        recipe = directory / "anyps5-recipe.json"
        run_id = json.loads(report.read_bytes())["run"]["id"]
        recipe.write_text(json.dumps({"format": "anyps5-recipe", "version": 1, "run": {"id": run_id}}), encoding="utf8")
        self.assertEqual(self.cli("analyze", directory), self.cli("analyze", report))
        self.cli("analyze", recipe, code=3)

    def test_worker_totals(self):
        threads = [{"thread": "worker", "busy_ms_per_frame": i, "wait_ms_per_frame": i + 1} for i in (1, 3)]
        for area in ("cpu", "gpu"):
            self.assertEqual(engine.comparison_metrics({area: {"threads": threads}}),
                             {area + ".worker.busy_ms_per_frame": 4, area + ".worker.wait_ms_per_frame": 6})

    def test_trace(self):
        first = self.cli("analyze", self.trace, "--thread", "presenter", "--compact")
        self.assertEqual(first, self.cli("analyze", self.trace, "--thread", "presenter"))
        item = first["artifacts"][0]
        self.assertEqual(item["performance"]["frame_time_p99_ms"], 20)
        self.assertEqual(len(item["cpu"]["threads"]), 1)
        self.assertNotIn("gpu", item)
        self.assertEqual(item["additional"]["future"], 42)
        self.assertIn("omitted", self.cli("analyze", self.trace, "--top", "1"))
        self.assertNotIn("omitted", self.cli("analyze", self.trace, "--full"))
        self.assertNotIn("cpu", self.cli("summary", self.trace)["artifacts"][0])
        self.cli("analyze", self.trace, "--thread", "absent", code=3)

    def test_trace_summary_compression_alias(self):
        path = self.folder / "aps5-summary.jsonl"
        plain = self.trace.with_suffix("")
        plain.write_bytes(gzip.decompress(self.trace.read_bytes()))
        self.trace.unlink()

        def trace_item(*rows, code=0):
            path.write_text("".join(json.dumps(row) + "\n" for row in rows), encoding="utf8")
            return next(item for item in self.cli("analyze", self.folder, code=code)["artifacts"] if item["kind"] == "trace")

        self.assertEqual(trace_item(SUMMARY)["performance"]["frames"], 3)
        exact = dict(SUMMARY, trace=plain.name, commit="exact")
        self.assertEqual(trace_item(exact, SUMMARY)["metadata"]["summary"], exact)
        self.assertIsNone(trace_item(exact, exact, SUMMARY, code=7)["metadata"]["summary"])
        self.assertIsNone(trace_item(SUMMARY, SUMMARY, code=7)["metadata"]["summary"])
        self.trace.write_bytes(gzip.compress(plain.read_bytes()))
        path.write_text(json.dumps(SUMMARY), encoding="utf8")
        traces = {item["artifact"]: item for item in self.cli("analyze", self.folder)["artifacts"] if item["kind"] == "trace"}
        self.assertIsNone(traces[plain.name]["metadata"]["summary"])
        self.assertEqual(traces[self.trace.name]["metadata"]["summary"], SUMMARY)
        plain.unlink()
        self.assertEqual(trace_item(exact)["performance"]["frames"], 3)

    def test_single_trace_summary_compression_alias(self):
        path = self.folder / "aps5-summary.jsonl"
        plain = self.trace.with_suffix("")
        plain.write_bytes(gzip.decompress(self.trace.read_bytes()))
        self.trace.unlink()

        def trace_item(*rows, code=0):
            path.write_text("".join(json.dumps(row) + "\n" for row in rows), encoding="utf8")
            return self.cli("analyze", plain, code=code)["artifacts"][0]

        item = trace_item(SUMMARY)
        self.assertEqual(item["metadata"]["summary"], SUMMARY)
        self.assertEqual(item["performance"]["frames"], 3)
        exact = dict(SUMMARY, trace=plain.name, commit="exact")
        self.assertEqual(trace_item(exact, SUMMARY)["metadata"]["summary"], exact)
        self.assertIsNone(trace_item(SUMMARY, SUMMARY, code=7)["metadata"]["summary"])
        self.trace.write_bytes(gzip.compress(plain.read_bytes()))
        self.assertIsNone(trace_item(SUMMARY)["metadata"]["summary"])

    def test_trace_summary_sibling_case(self):
        plain = self.trace.with_suffix("")
        compressed = self.trace.read_bytes()
        self.trace.unlink()
        plain.write_bytes(gzip.decompress(compressed))
        self.trace.with_suffix(".GZ").write_bytes(compressed)
        (self.folder / "aps5-summary.jsonl").write_text(json.dumps(SUMMARY), encoding="utf8")

        single = self.cli("analyze", plain)["artifacts"][0]
        directory = self.cli("analyze", self.folder)["artifacts"]
        scanned = next(item for item in directory if item["artifact"] == plain.name)
        self.assertEqual(scanned["metadata"]["summary"], single["metadata"]["summary"])
        self.assertEqual(scanned["performance"]["frames"], single["performance"]["frames"])
        if self.trace.exists():
            self.assertIsNone(scanned["metadata"]["summary"])

    def test_trace_summary_overlong_alternate(self):
        import diagnostics
        plain = self.trace.with_suffix("")
        plain.write_bytes(gzip.decompress(self.trace.read_bytes()))
        self.trace.unlink()
        (self.folder / "aps5-summary.jsonl").write_text(json.dumps(SUMMARY), encoding="utf8")
        exists = Path.exists

        def check(path):
            if path == self.trace:
                raise OSError(errno.ENAMETOOLONG, "File name too long", str(path))
            return exists(path)

        for source in (plain, self.folder):
            with self.subTest(source=source), mock.patch.object(Path, "exists", check):
                result = engine.analyze_capture(source, diagnostics.arguments(["analyze", str(source)]))
                self.assertEqual(result["status"], "complete", result["errors"])
                trace = next(item for item in result["artifacts"] if item["kind"] == "trace")
                self.assertEqual(trace["metadata"]["summary"], SUMMARY)
                self.assertEqual(trace["performance"]["frames"], 3)

    def test_case_insensitive_capture_extensions(self):
        capture_dir = self.folder / "upper"
        capture_dir.mkdir()
        summary_row = dict(SUMMARY, trace="TRACE.JSON")
        (capture_dir / "APS5-SUMMARY.JSONL").write_text(json.dumps(summary_row) + "\n", encoding="utf8")
        (capture_dir / "TRACE.JSON.GZ").write_bytes(self.trace.read_bytes())
        (capture_dir / "CAPTURE.JSON").write_text("{}", encoding="utf8")
        report = self.cli("analyze", capture_dir)
        self.assertEqual(report["status"], "complete")
        self.assertEqual(report["errors"], [])
        self.assertEqual([item["kind"] for item in report["artifacts"]], ["summary", "trace"])
        self.assertEqual(report["artifacts"][1]["metadata"]["summary"], summary_row)

        log_path = self.folder / "AUDIO.LOG"
        log_path.write_text("[audioout] port 1 did not drain\n", encoding="utf8")
        log_report = self.cli("analyze", log_path)
        self.assertEqual(log_report["errors"], [])
        self.assertEqual(log_report["artifacts"][0]["kind"], "log")
        self.assertIn("did not drain", log_report["artifacts"][0]["audio"])

    def test_read_limit(self):
        import tracemalloc
        tracemalloc.start()
        try:
            engine.read_document(self.trace)
            self.assertLess(tracemalloc.get_traced_memory()[1], 2 * 1024 * 1024)
        finally:
            tracemalloc.stop()
        with mock.patch.object(engine.capture, "MAX_TRACE_JSON_BYTES", 100):
            with self.assertRaisesRegex(ValueError, "exceeds"):
                engine.read_document(self.trace)

    def test_bad_input(self):
        for raw in (b"", b"{", b"[]", b'{"traceEvents":null}', b'[{"ph":"X"}]', b'[NaN]', b'{"x":0,"x":1}'):
            self.trace.write_bytes(gzip.compress(raw))
            self.cli("analyze", self.trace, code=3)
        self.trace.write_bytes(b"invalid")
        self.cli("analyze", self.trace, code=3)
        self.cli("analyze", self.trace, "--budget-ms", "nan", code=2)
        self.cli("summary", self.folder / "missing", code=3)

    def test_budget(self):
        data = self.cli("analyze", self.trace, "--budget-ms", "15")["artifacts"][0]
        if engine.available_budget():
            self.assertEqual(data["frames"]["diagnostics"]["over_budget"], 1)
        else:
            self.assertIn("frame_diagnostics", str(data["quality"]["unavailable"]))

    def test_sanitized_paths(self):
        data = engine.bounded({"items": [{"values": [1, 2], "secret": [1, 2]}], "other": [3, 4]}, 1)
        safe = engine.sanitize(data)
        self.assertEqual(safe["omitted"], {"/items/0/values": 1, "/other": 1})
        self.assertEqual(safe["items"][0]["secret"], "[redacted]")

        safe = engine.sanitize(engine.bounded({"/private/a": [1, 2], "/private/b": [3, 4, 5]}, 1))
        self.assertEqual(safe["omitted"], {"/[redacted]": 1, "/redacted-" + engine.identifier("/private/b"): 2})
        self.assertNotIn("private", json.dumps(safe))

    def test_missing_identity(self):
        before = dict(kind="log", artifact="before", findings=[])
        after = dict(kind="log", artifact="after", findings=[])
        for item, library, name in ((before, "lib!a", "b"), (after, "lib", "a!b")):
            item["findings"].append(dict(category="missing", subject="lib!a!b",
                                         evidence=dict(library=library, name=name)))
        result = engine.compare_captures(dict(artifacts=[before], errors=[], status="complete"),
                                         dict(artifacts=[after], errors=[], status="complete"))
        row = result["comparisons"][0]
        self.assertEqual(row["new"], ["missing/lib!a!b"])
        self.assertEqual(row["no_longer_observed"], row["new"])
        self.assertEqual(row["new_missing"], [dict(library="lib", name="a!b", label="missing/lib!a!b")])
        self.assertEqual(row["no_longer_observed_missing"],
                         [dict(library="lib!a", name="b", label="missing/lib!a!b")])

        before["findings"] = []
        after["findings"] = [dict(category="missing", subject="?!name", evidence=dict(library=x, name="name"))
                             for x in ("?", None, "")]
        row = engine.compare_captures(dict(artifacts=[before], errors=[], status="complete"),
                                      dict(artifacts=[after], errors=[], status="complete"))["comparisons"][0]
        self.assertEqual([item["library"] for item in row["new_missing"]], [None, "", "?"])

    def test_trace_limits(self):
        presents = [dict(name="present", ph="i", ts=i * 10, tid=1, args=dict(present=i)) for i in range(1500)]
        slices = [dict(name="work", ph="X", ts=0, dur=15000, tid=1) for _ in range(1500)]
        self.trace.write_bytes(gzip.compress(json.dumps(presents + slices).encode()))
        self.cli("analyze", self.trace, "--top", "1")
        self.cli("analyze", self.trace, "--full", code=3)
        marker = dict(name="trace buffer full", ph="i", ts=1500, tid=1, args=dict(events_lost=1))
        self.trace.write_bytes(gzip.compress(json.dumps(presents + [marker] * 1500).encode()))
        result = self.cli("analyze", self.trace, code=7)
        self.assertEqual(result["artifacts"][0]["quality"]["events_lost"], 1500)
        self.trace.write_bytes(gzip.compress(json.dumps(presents[:2] + slices + [marker] * 1500).encode()))
        self.cli("analyze", self.trace, code=3)

        early = dict(marker, ts=1)
        self.trace.write_bytes(gzip.compress(json.dumps(presents[:2] + slices + [early] * 1500).encode()))
        self.cli("analyze", self.trace, code=7)
        late = [dict(slices[0], tid=i, ts=20000) for i in range(1500)]
        self.trace.write_bytes(gzip.compress(json.dumps(presents + late).encode()))
        self.cli("analyze", self.trace, "--full", code=3)

    def test_summary_companions(self):
        path = self.folder / "aps5-summary.jsonl"
        path.write_text((json.dumps(SUMMARY) + "\n") * 2, encoding="utf8")
        result = self.cli("analyze", self.folder, code=7)
        trace = next(item for item in result["artifacts"] if item["kind"] == "trace")
        self.assertIn("Multiple matching summaries", trace["quality"]["warnings"])
        path.write_text(json.dumps(SUMMARY), encoding="utf8")
        result = self.cli("analyze", self.trace)
        self.assertEqual(result["artifacts"][0]["metadata"]["summary"]["trace"], self.trace.name)

        with mock.patch.object(engine.capture, "MAX_TRACE_JSON_BYTES", 32):
            with self.assertRaisesRegex(ValueError, "exceeds"):
                engine.analyze_capture(path, mock.Mock())
        end = dict(name="present window end", ph="i", ts=50000, tid=2)
        self.trace.write_bytes(gzip.compress(json.dumps(EVENTS + [end]).encode()))
        result = self.cli("analyze", self.trace, code=7)
        item = result["artifacts"][0]
        self.assertIsNone(item["metadata"]["summary"])
        self.assertEqual(item["frames"]["window_ms"], 50)

        path.write_text(json.dumps(dict(SUMMARY, trace_dropped=True)), encoding="utf8")
        item = self.cli("analyze", self.trace, code=7)["artifacts"][0]
        self.assertIn("Trace events dropped", item["quality"]["warnings"])
        path.write_bytes(b'{}\r{}\r\n{}')
        self.assertEqual(engine.digest.load_summary_lines(path, max_bytes=9), [{}, {}, {}])
        with self.assertRaisesRegex(ValueError, "exceeds"):
            engine.digest.load_summary_lines(path, max_bytes=8)

    def test_summary_must_match_recorded_presents(self):
        path = self.folder / "aps5-summary.jsonl"
        for row in (dict(SUMMARY, presents=4),
                    dict(SUMMARY, window=dict(SUMMARY["window"], first_present=400, spec="frames 400:3", ms=80)),
                    dict(SUMMARY, window=dict(SUMMARY["window"], ms=18))):
            path.write_text(json.dumps(row), encoding="utf8")
            with self.subTest(row=row):
                item = self.cli("analyze", self.trace, code=7)["artifacts"][0]
                self.assertIsNone(item["metadata"]["summary"])
                self.assertEqual(item["frames"]["window_ms"], 30)
                self.assertEqual(item["performance"]["frame_time_max_ms"], 20)

    def test_empty_interval_has_no_per_present_baseline(self):
        before, after = self.folder / "before.jsonl", self.folder / "after.jsonl"
        empty = interval_line(0, 30, 0, 0, presents=0, frame_ms=dict(p50=0, p90=0, p99=0, max=0))
        before.write_text(json.dumps(empty), encoding="utf8")
        after.write_text(json.dumps(interval_line(0, 30, 20, 5)), encoding="utf8")
        item = self.cli("analyze", before)["artifacts"][0]
        self.assertNotIn("performance", item)
        self.assertNotIn("gpu", item)
        self.assertEqual(item["metadata"], [empty])
        metrics = self.cli("compare", before, after)["comparisons"][0]["metrics"]
        for key in ("frame_time_p99_ms", "gpu.gpu_busy_ms_per_present"):
            self.assertIsNone(metrics[key]["baseline"])
            self.assertIsNone(metrics[key]["change"])

    def test_compare_interval_window_settings(self):
        before, after = self.folder / "before.jsonl", self.folder / "after.jsonl"
        env = dict(SUMMARY["env"], APS5_TRACE_SUMMARY_EVERY="30")
        row = interval_line(0, 30, 20, 5, env=env)
        before.write_text(json.dumps(row), encoding="utf8")
        after.write_text(json.dumps(interval_line(30, 60, 25, 6, env=env)), encoding="utf8")
        result = self.cli("compare", before, after)["comparisons"][0]
        self.assertEqual(result["configuration_differences"], {})
        after.write_text(json.dumps(dict(SUMMARY, env=env)), encoding="utf8")
        result = self.cli("compare", before, after)["comparisons"][0]
        self.assertEqual(result["comparability"], "incomparable")
        self.assertEqual(result["configuration_differences"]["window.spec"], ["summary_every 30", "frames 600:3"])

    def test_compare_interval_build_state(self):
        before, after = self.folder / "before.jsonl", self.folder / "after.jsonl"
        env = dict(SUMMARY["env"], APS5_TRACE_SUMMARY_EVERY="30")
        note = "Source tree state differs, the commit alone does not identify the build"
        before.write_text(json.dumps(interval_line(0, 30, 20, 5, env=env)), encoding="utf8")
        for dirty, expected in ((True, True), (None, True), (False, False)):
            after.write_text(json.dumps(interval_line(30, 60, 22, 6, env=env, commit="def", dirty=dirty)), encoding="utf8")
            result = self.cli("compare", before, after)
            self.assertEqual(result["comparisons"][0]["configuration_differences"], {})
            self.assertEqual(result["comparisons"][0]["comparability"], "unverified")
            self.assertEqual(note in result["limitations"], expected)

    def test_summary_byte_order_mark(self):
        path = self.folder / "aps5-summary.jsonl"
        path.write_text(json.dumps(SUMMARY) + "\n", encoding="utf-8-sig")
        self.assertEqual(self.cli("analyze", path)["artifacts"][0]["kind"], "summary")
        item = self.cli("analyze", self.trace)["artifacts"][0]
        self.assertEqual(item["metadata"]["summary"], SUMMARY)
        for data in (b"\xef\xbb\xbf{}\n{}\n", b"\xef\xbb\xbf{}\r{}\r\n"):
            path.write_bytes(data)
            self.assertEqual(engine.digest.load_summary_lines(path, max_bytes=len(data)), [{}, {}])
        path.write_bytes(b"{}\n\xef\xbb\xbf{}\n")
        with self.assertRaisesRegex(ValueError, "aps5-summary.jsonl:2: invalid JSON"):
            engine.digest.load_summary_lines(path, max_bytes=100)

    def test_incomplete_totals_are_not_event_loss(self):
        path = self.folder / "aps5-summary.jsonl"
        unbound = {"owned_draw_counts": {"OwnedDraw.unbound": 1}}
        for details, lost in (({"trace_dropped_threads": {"worker": {"totals_full": True}}}, False),
                              (unbound, False),
                              (dict(unbound, interval_start_s=0, interval_end_s=1), False),
                              ({}, True),
                              ({"trace_dropped_threads": {"worker": {}}}, True),
                              ({"trace_dropped_threads": {"gpu": {"totals_full": True, "events_lost": 3}}}, True)):
            with self.subTest(details=details):
                path.write_text(json.dumps(dict(SUMMARY, trace_dropped=True, **details)), encoding="utf-8")
                report = self.cli("analyze", self.folder, code=7)
                self.assertEqual(report["status"], "incomplete")
                self.assertEqual([f["category"] for f in report["findings"]], ["loss"] if lost else [])
                for item in report["artifacts"]:
                    expected = "Summary reports incomplete trace data"
                    if lost:
                        expected = "Trace events dropped" if item["kind"] == "trace" else "Summary reports dropped events"
                    self.assertIn(expected, item["quality"]["warnings"])

    def test_loss_reason_survives_a_duration_mismatch(self):
        end = {"name": "present window end", "ph": "i", "ts": 50000, "tid": 2}
        self.trace.write_bytes(gzip.compress(json.dumps(EVENTS + [end]).encode()))
        path = self.folder / "aps5-summary.jsonl"
        for threads, lost in (({"worker": {"totals_full": True}}, False), ({"worker": {"events_lost": 3}}, True)):
            with self.subTest(threads=threads):
                path.write_text(json.dumps(dict(SUMMARY, trace_dropped=True, trace_dropped_threads=threads)), encoding="utf-8")
                report = self.cli("analyze", self.trace, code=7)
                self.assertEqual([f["category"] for f in report["findings"]], ["loss"] if lost else [])
                self.assertEqual(report["artifacts"][0]["quality"]["warnings"][:2],
                                 ["Summary duration disagrees with recorded window end",
                                  "Trace events dropped" if lost else "Summary reports incomplete trace data"])

    def test_malformed_interval_loss_details(self):
        path = self.folder / "aps5-summary.jsonl"
        row = dict(SUMMARY, interval_start_s=0, interval_end_s=1, trace_dropped=True)
        for threads in ([], {"worker": 1}, {"worker": {"events_lost": -1}}):
            with self.subTest(threads=threads):
                path.write_text(json.dumps(dict(row, trace_dropped_threads=threads)), encoding="utf-8")
                self.assertIn("trace_dropped_threads", self.cli("analyze", path, code=3)["errors"][0]["message"])

    def test_incomplete(self):
        marker = {"name": "trace buffer full", "ph": "i", "ts": 1500, "tid": 1, "args": {"events_lost": 8}}
        self.trace.write_bytes(gzip.compress(json.dumps(EVENTS + [marker]).encode()))
        self.assertEqual(self.cli("analyze", self.trace, code=7)["artifacts"][0]["quality"]["events_lost"], 8)
        self.trace.write_bytes(gzip.compress(json.dumps(EVENTS + [EVENTS[-2]]).encode()))
        self.cli("analyze", self.trace, code=7)

    def test_optional_summary(self):
        path = self.folder / "aps5-summary.jsonl"
        path.write_text(json.dumps(SUMMARY))
        item = self.cli("analyze", self.trace)["artifacts"][0]
        self.assertEqual(item["metadata"]["summary"]["trace"], self.trace.name)
        for text in ("{", json.dumps(dict(SUMMARY, window=None))):
            path.write_text(text)
            item = self.cli("analyze", self.trace, code=7)["artifacts"][0]
            self.assertEqual(item["kind"], "trace")
            self.assertIsNone(item["metadata"]["summary"])
            self.assertIn("Cannot use optional aps5-summary.jsonl", item["quality"]["warnings"])

    def test_unusable_transfer_bytes_keep_the_trace(self):
        path = self.folder / "aps5-summary.jsonl"
        path.write_text(json.dumps(dict(SUMMARY, transfer_bytes={"buffer_upload": 4, "total": 4})), encoding="utf8")
        item = self.cli("analyze", self.trace)["artifacts"][0]
        self.assertEqual(item["metadata"]["summary"]["transfer_bytes"], {"buffer_upload": 4, "total": 4})
        for transfers in (None, {"buffer_upload": 4}, {"buffer_upload": 4, "total": 5}, {"later_reason": 4, "total": 4}):
            path.write_text(json.dumps(dict(SUMMARY, transfer_bytes=transfers)), encoding="utf8")
            for source in (self.trace, self.folder):
                with self.subTest(transfers=transfers, source=source.name):
                    result = self.cli("analyze", source, code=7)
                    self.assertEqual(result["errors"], [])
                    item = next(item for item in result["artifacts"] if item["kind"] == "trace")
                    self.assertIsNone(item["metadata"]["summary"])
                    self.assertIn("Cannot use optional summary", item["quality"]["warnings"])
                    self.assertIn("performance", item)

    def test_summary_and_compare(self):
        path = self.folder / "aps5-summary.jsonl"
        path.write_text(json.dumps(SUMMARY), encoding="utf8")
        self.assertEqual(len(self.cli("analyze", self.folder)["artifacts"]), 2)
        second = self.folder / "other.jsonl"
        second.write_text(json.dumps(dict(SUMMARY, driver="different")), encoding="utf8")
        row = self.cli("compare", path, second)["comparisons"][0]
        self.assertEqual(row["comparability"], "incomparable")
        self.assertIn("driver", row["configuration_differences"])
        self.cli("compare", path, self.trace, code=3)

    def test_compare_preserves_native_configuration(self):
        before, after = self.folder / "before.jsonl", self.folder / "after.jsonl"
        before.write_text(json.dumps(dict(SUMMARY, scene="intro")), encoding="utf8")
        after.write_text(json.dumps(dict(SUMMARY, resolution="1280x720", scene="battle")), encoding="utf8")
        report = self.cli("compare", before, after, "--top", "1")
        row = report["comparisons"][0]
        self.assertEqual(row["native"]["configuration_differences"],
                         {"resolution": {"baseline": SUMMARY["resolution"], "candidate": "1280x720"}})
        self.assertEqual(row["configuration_differences"], {"resolution": [SUMMARY["resolution"]], "scene": ["intro"]})
        self.assertEqual(report["omitted"]["/comparisons/0/configuration_differences/resolution"], 1)

    def test_report_gpu_sections_follow_independent_coverage(self):
        data = json.loads((FIXTURES / "stop-unsupported-shader.json").read_text(encoding="utf8"))
        path = self.folder / "report.json"
        shaders = {"unsupported": data["shaders"]["unsupported"], "imageFormats": [], "descriptors": [],
                   "compiled": 0, "failed": 0}
        data["shaders"] = shaders
        data["coverage"].update(shaders=False, descriptors=False)
        path.write_text(json.dumps(data), encoding="utf8")
        item = self.cli("analyze", path, "--section", "gpu")["artifacts"][0]
        self.assertEqual(item["gpu"], {key: shaders[key] for key in ("unsupported", "imageFormats")})

        data["coverage"].update(shaders=True, unsupported=False, imageFormats=False)
        shaders.update(compiled=2, unsupported=[])
        path.write_text(json.dumps(data), encoding="utf8")
        item = self.cli("analyze", path)["artifacts"][0]
        self.assertEqual(item["gpu"], {"compiled": 2, "failed": 0})
        self.assertEqual(item["additional"]["shaders"], shaders)

        data["coverage"].update(shaders=False, descriptors=True)
        shaders["compiled"] = 0
        path.write_text(json.dumps(data), encoding="utf8")
        item = self.cli("analyze", path, "--section", "gpu")["artifacts"][0]
        self.assertEqual(item["gpu"], {"descriptors": []})

    def test_unrecorded_milestones_are_not_zero_presents(self):
        uncovered = FIXTURES / "missing-metadata-gpu.json"
        measured = FIXTURES / "zero-present.json"
        item = self.cli("summary", uncovered)["artifacts"][0]
        self.assertIsNone(item["outcome"]["framesPresented"])
        self.assertIn("Milestone data was not collected", item["quality"]["unavailable"])
        self.assertNotIn("startup", self.cli("guide", "--input", uncovered)["suggested_topics"])
        self.assertEqual(self.cli("summary", measured)["artifacts"][0]["outcome"]["framesPresented"], 0)
        self.assertIn("startup", self.cli("guide", "--input", measured)["suggested_topics"])

    def test_reports(self):
        path = FIXTURES / "stop-missing-function.json"
        data = json.loads(path.read_text(encoding="utf8"))
        data["missing"]["functions"] *= 2
        data["secret"] = "private"
        data["unknown"] = "C:\\Users\\personal\\log"
        copy = self.folder / "copy.json"
        copy.write_text(json.dumps(data), encoding="utf8")
        result = self.cli("analyze", copy, "--sanitize")
        self.assertNotIn("private", str(result))
        self.assertNotIn("personal", str(result))
        self.assertEqual(result["findings"][0]["evidence"]["stop"]["source"], data["stop"]["source"])
        self.assertNotIn("private", engine.sanitize("/home/private/file"))
        self.assertNotIn("private", engine.sanitize("core/../private/file.cpp"))
        self.assertEqual(result["findings"][1]["evidence"]["calls"], 2)
        self.assertEqual(len(self.cli("findings", path, "--severity", "high")["findings"]), 1)
        self.assertTrue(self.cli("compare", FIXTURES / "stop-none.json", path)["comparisons"][0]["new"])

    def test_sanitized_comparison_names_its_findings(self):
        for name, subject in (("stop-crash.json", "stop/crash"),
                              ("stop-missing-function.json", "missing/libSceNpTrophy!sceNpTrophyCreateContext")):
            pair = [FIXTURES / "stop-none.json", FIXTURES / name]
            for files, key in ((pair, "new"), (pair[::-1], "no_longer_observed")):
                plain, clean = (self.cli("compare", *files, *flags)["comparisons"][0][key] for flags in ((), ("--sanitize",)))
                self.assertIn(subject, plain)
                self.assertEqual(clean, plain)

    def test_sanitize_keeps_guest_names_and_masks_private_text(self):
        for value in ("sceUserServiceInitialize", "sceNpAuthGetIdTokenV3", "_sceKernelAddUserEvent", "libSceUserService",
                      "libSceUserService.guest.prx", "libSceHttp2.sprx", "libSceHttp2!sceHttp2SetCookieBox",
                      "?!sceUserServiceGetEvent", "Called libSceHttp2 sceHttp2SetCookieBox, which is not implemented."):
            self.assertEqual(engine.sanitize([value]), [value])
        for value in ("user_name", "libby_user_token", "libsecret_token.prx", "Zsecret_token", "sce_user_token",
                      "sceUserServiceInitialize password=private", "tools/user_alice.py"):
            self.assertEqual(engine.sanitize(value), "[redacted]")
        self.assertEqual(engine.sanitize("core/libs/prx/libSceNet/Export.cpp:12"), "core/libs/prx/libSceNet/Export.cpp:12")
        for value, clean in (({"file": "audio/alice.wav"}, {"file": "audio[redacted]"}),
                             ({"artifact": "sceUserAlice", "subject": "sceUserServiceInitialize"},
                              {"artifact": "[redacted]", "subject": "sceUserServiceInitialize"}),
                             ({"baseline": "sceUserAlice", "candidate": "trace.json"}, {"baseline": "[redacted]", "candidate": "trace.json"}),
                             ({"comparability": "custom", "new": [1]}, {"comparability": "custom", "new": [1]}),
                             ({"comparability": "custom", "new": ["audio/alice.wav"]}, {"comparability": "custom", "new": ["audio[redacted]"]}),
                             ({"comparisons": [{"new": ["audio/alice.wav"]}]}, {"comparisons": [{"new": ["audio[redacted]"]}]})):
            self.assertEqual(engine.sanitize({"additional": value}), {"additional": clean})
        for row, clean in (({"new": ["audio/a"]}, {"new": ["audio/a"]}), ("audio/a", "audio[redacted]"),
                           ({"new": ["audio/a", 1], "no_longer_observed": None}, {"new": ["audio[redacted]", 1], "no_longer_observed": None})):
            self.assertEqual(engine.sanitize({"comparisons": [row]}), {"comparisons": [clean]})

    def test_sanitize_keeps_repository_links(self):
        links = {"debt": "docs/dev/debt/libSceUserService.md",
                 "declaration": "core/libs/prx/libSceUserService/Export.cpp:12"}
        for value in (*links.values(), "docs/dev/debt/libSceNet.md", "docs/dev/debt/libSceAjm.native.md",
                      "core/libs/prx/libSceAjm.native/Export.cpp:7",
                      "core/libs/prx/libkernel/SysExports.Mapper.cpp:9", "core/libs/prx/libSceHttp2/Cookies.cpp:3"):
            self.assertEqual(engine.sanitize(value), value)
        for value in ("core/libs/prx/libSceUserService/private.cpp", "docs/dev/debt/user_alice.md"):
            self.assertEqual(engine.sanitize(value), "[redacted]")
        for value in ("core/../private.cpp", "core/.private/file.cpp", "docs/private/alice.md",
                      "docs/dev/debt/../private.md", "/home/private/docs/dev/debt/libSceNet.md"):
            self.assertNotIn("private", engine.sanitize(value))
            self.assertIn("[redacted]", engine.sanitize(value))
        data = json.loads((FIXTURES / "stop-missing-function.json").read_text(encoding="utf8"))
        data["missing"]["functions"] = [dict(library="libSceUserService", name="sceUserServiceGetEvent", calls=1)]
        report = self.folder / "report.json"
        report.write_text(json.dumps(data), encoding="utf8")
        plain, clean = (self.cli("aggregate", report, "--full", *flags)["evidence"][0]["finding"]["evidence"]["links"]
                        for flags in ((), ("--sanitize",)))
        self.assertEqual(plain["debt"], links["debt"])
        self.assertEqual(clean, plain)

    def test_sanitize_splits_the_category_of_comparison_findings_only_once(self):
        def compared(finding):
            return engine.sanitize({"comparisons": [{"comparability": "unverified", "new": [finding],
                                                     "no_longer_observed": []}]})["comparisons"][0]["new"][0]
        for value in ("missing/?!sceUserServiceGetEvent", "loss/Dropped events"):
            self.assertEqual(compared(value), value)
        for value in ("missing//home/private/file", "stop/password=private", "audio//Users/private", "stop/C:\\Users\\private"):
            self.assertRegex(compared(value), r"^(?:missing|stop|audio)/\[redacted\]$")
        self.assertEqual(compared("stop/" * 5000 + "crash"), "stop/stop[redacted]")
        self.assertEqual(compared("stop/" + "a" * 1000000), "stop/" + "a" * 1000000)
        self.assertEqual(engine.sanitize("written by alice.b+c@example.com today"), "written by [redacted]")

    def test_sanitized_history_and_comparison_keep_finding_labels(self):
        data = json.loads((FIXTURES / "stop-missing-function.json").read_text(encoding="utf8"))
        functions = ("libSceNpTrophy!sceNpTrophyCreateContext", "libSceUserService!sceUserServiceGetEvent")
        paths = []
        for number, names in enumerate((functions, functions[1:], functions)):
            data["run"]["id"] = f"{number:032x}"
            data["missing"]["functions"] = [dict(zip(("library", "name"), name.split("!")), calls=1) for name in names]
            paths.append(self.folder / f"{number}.json")
            paths[-1].write_text(json.dumps(data), encoding="utf8")
        data["truncated"]["functions"] = 1
        data["run"]["id"] = f"{3:032x}"
        data["missing"]["functions"] = []
        partial = self.folder / "partial.json"
        partial.write_text(json.dumps(data), encoding="utf8")
        plain, clean = (self.cli("history", *paths, partial, *flags, code=7)["transitions"]
                        for flags in ((), ("--sanitize",)))
        self.assertEqual(clean, plain)
        self.assertEqual(clean[1]["seen_again"], ["missing/" + functions[0]])
        self.assertIn("missing/" + functions[1], clean[2]["unconfirmed"])
        for files in (paths[:2], paths[1::-1], (FIXTURES / "stop-none.json", paths[1])):
            plain, clean = (self.cli("compare", *files, *flags)["comparisons"][0] for flags in ((), ("--sanitize",)))
            for key in ("new", "new_missing", "no_longer_observed", "no_longer_observed_missing"):
                self.assertEqual(clean[key], plain[key])
        private = {"label": "missing/password=private", "name": "password=private"}
        safe = engine.sanitize({"transitions": [{"persistent": ["stop//home/private"]}],
                                "comparisons": [{"new": [], "new_missing": [private]}]})
        self.assertNotIn("private", json.dumps(safe))

    def test_summary_findings_keep_most_called_functions(self):
        data = json.loads((FIXTURES / "stop-missing-function.json").read_text(encoding="utf8"))
        data["missing"]["functions"] = [
            {"library": "libSceAudioOut", "name": "sceAudioOutOpen", "calls": 2},
            {"library": "libSceVideoOut", "name": "sceVideoOutGetResolutionStatus", "calls": 3},
            {"library": "libSceGnmDriver", "name": "sceGnmDrawIndexAuto", "calls": 500},
            {"library": "libSceNpCommon", "name": "sceNpCommonFoo", "calls": 7},
            {"library": "libSceNpTrophy", "name": "sceNpTrophyCreateContext", "calls": 1},
        ]
        path = self.folder / "report.json"
        path.write_text(json.dumps(data), encoding="utf8")
        summary = self.cli("summary", path)
        self.assertEqual([item["subject"] for item in summary["findings"]][1:], [
            "libSceGnmDriver!sceGnmDrawIndexAuto", "libSceNpCommon!sceNpCommonFoo"])
        self.assertEqual(summary["omitted"], {"/findings": 3})
        guide = self.cli("guide", "--input", path, "--top", "3")
        self.assertEqual([row["id"] for row in guide["findings"]], [row["id"] for row in summary["findings"]])
        self.assertEqual(guide["findings_omitted"], 3)

    def test_timeline_thread_filter_preserves_capture_window(self):
        events = [
            {"ph": "M", "tid": 1, "name": "thread_name", "args": {"name": "worker"}},
            {"ph": "M", "tid": 3, "name": "thread_name", "args": {"name": "idle"}},
            {"ph": "X", "tid": 1, "name": "work", "ts": 0, "dur": 2000},
            {"ph": "X", "tid": 2, "name": "later", "ts": 8000, "dur": 2000},
        ]
        self.trace.write_bytes(gzip.compress(json.dumps(events).encode()))
        output = self.folder / "worker.html"
        self.assertEqual(self.cli("timeline", self.trace, "--thread", "worker", "--output", output)["bars"], 1)
        self.assertIn('width="200.00"', output.read_text(encoding="utf8"))
        self.assertEqual(self.cli("timeline", self.trace, "--thread", "idle", "--output", self.folder / "idle.html")["bars"], 0)

    def test_timeline_reports_recorded_loss(self):
        marker = dict(name="trace buffer full", ph="i", ts=28500, pid=7, tid=1, s="t", args=dict(events_lost=3))
        self.trace.write_bytes(gzip.compress(json.dumps({"traceEvents": EVENTS + [marker]}).encode()))
        output = self.folder / "loss.html"
        result = self.cli("timeline", self.trace, "--output", output, code=7)
        self.assertEqual(result["status"], "incomplete")
        self.assertEqual(result["events_lost"], 3)
        self.assertGreater(result["bars"], 0)
        self.assertIn("3 recorded lost events", output.read_text(encoding="utf8"))
        filtered = self.folder / "presenter.html"
        result = self.cli("timeline", self.trace, "--thread", "presenter", "--output", filtered)
        self.assertEqual(result["status"], "complete")
        self.assertIn("0 recorded lost events", filtered.read_text(encoding="utf8"))

    def test_timeline_preserves_fractional_slice_ends(self):
        events = [{"ph": "X", "tid": 1, "name": "last", "ts": 20000.1, "dur": 1.1}]
        self.trace.write_bytes(gzip.compress(json.dumps(events).encode()))
        output = self.folder / "fractional.html"
        self.assertEqual(self.cli("timeline", self.trace, "--output", output)["bars"], 1)
        page = output.read_text(encoding="utf8")
        self.assertIn("<title>last (", page)
        self.assertNotIn("clipped", page)

    def test_timeline(self):
        output = self.folder / "page.html"
        self.assertGreater(self.cli("timeline", self.trace, "--output", output)["bars"], 0)
        self.assertIn("<svg", output.read_text(encoding="utf8"))
        self.cli("timeline", self.trace, "--output", output, code=3)

    def report_file(self, number, title="PPSA12345", missing=True, partial=False):
        data = json.loads((FIXTURES / "stop-missing-function.json").read_text(encoding="utf8"))
        data["game"]["titleId"] = title
        data["run"]["id"] = f"{number:032x}"
        data["truncated"]["functions"] = int(partial)
        if not missing:
            data["missing"]["functions"] = []
            data["stop"]["kind"] = "none"
            data["run"]["exit"] = "normal"
        path = self.folder / f"report{number}.json"
        path.write_text(json.dumps(data))
        return path

    def test_aggregate_runs(self):
        first = self.report_file(1)
        self.report_file(2)
        self.report_file(3, "PPSA98765")
        (self.folder / "duplicate.json").write_bytes(first.read_bytes())
        result = self.cli("aggregate", self.folder, "--group-by", "library")
        self.assertEqual(result["duplicates"], 1)
        row = result["groups"][0]
        self.assertEqual((row["titles"], row["runs"], row["calls"]), (2, 3, 3))
        first.write_text(first.read_text().replace("PPSA12345", "PPSA45678"))
        (self.folder / "invalid.json").write_text("{")
        result = self.cli("aggregate", self.folder, "--group-by", "finding", code=7)
        self.assertEqual(result["runs"], 2)
        self.assertEqual(result["total_groups"], 2)
        self.assertEqual(len(result["errors"]), 2)

    def test_audio_log_keeps_memory_without_matching_mappings(self):
        log = self.folder / "run.log"
        audio = "[audioout] port 1: device 3 did not drain in 200 ms\n"
        empty = {"events": [], "omitted": 0, "operations": {}}
        for lines, expected in ((audio + "[memory] map anon 0x100+0x20\n", empty), (audio, None)):
            log.write_text(lines, encoding="utf8")
            artifact = self.cli("analyze", log, "--address", "0x9000")["artifacts"][0]
            self.assertEqual(artifact.get("memory"), expected)
            self.assertIn("did not drain", artifact["audio"])

    def test_aggregate_counts_duplicates_of_each_conflicting_report(self):
        folder = self.folder / "reports"
        folder.mkdir()
        data = json.loads((FIXTURES / "stop-none.json").read_text(encoding="utf8"))
        for index, calls in enumerate((2, 7, 7, 2)):
            data["missing"]["functions"] = [dict(library="libSample", name="paint", calls=calls)]
            (folder / f"{index}.json").write_text(json.dumps(data), encoding="utf8")
        result = self.cli("aggregate", folder, code=7)
        self.assertEqual(result["duplicates"], 2)
        self.assertEqual((result["runs"], result["groups"], len(result["errors"])), (0, [], 1))

    def test_evidence_index(self):
        import diagnostic_history as history

        path = self.report_file(1)
        archive = self.folder / "archive.json"
        result = self.cli("aggregate", path, "--full", "--output", archive)
        path.unlink()
        row = result["groups"][0]
        for option, key in (("--group", "group"), ("--finding", "sample")):
            data = self.cli("evidence", archive, option, row[key])
            self.assertEqual(data["evidence"], result["evidence"])
        self.cli("evidence", archive, "--group", "unknown", code=3)
        self.assertEqual(history.source_links("../lib", "name", {}), {})
        source = self.folder / "core/libs/prx/libTest/Export.cpp"
        source.parent.mkdir(parents=True)
        source.write_text("int APS5_VABI testCall()")
        with mock.patch.object(engine, "ROOT", self.folder / "tools"):
            self.assertEqual(history.source_links("libTest", "testCall", {})["declaration"],
                             "core/libs/prx/libTest/Export.cpp:1")

    def test_compare_series(self):
        first, second, third = self.report_file(1), self.report_file(2, missing=False), self.report_file(3)
        steps = self.cli("history", first, second, third)["transitions"]
        self.assertTrue(steps[0]["no_longer_observed"])
        self.assertEqual(steps[0]["no_longer_observed"], steps[1]["seen_again"])
        last = self.report_file(4, missing=False, partial=True)
        self.assertIn("unconfirmed", self.cli("history", first, last, code=7)["transitions"][0])
        self.cli("history", first, first, code=3)
        self.cli("history", first, self.report_file(5, "PPSA99999"), code=3)

    def test_memory_range_arguments(self):
        log = self.folder / "memory.log"
        log.write_text("[memory] map anon 0x0+0x20\n[memory] map anon 0x1000+0x20\n")
        args = ("analyze", log, "--section", "memory")
        for flags in (("--address", ""), ("--length", "1"), ("--length", "4"),
                      ("--address", "0", "--length", ""), ("--address", "0", "--length", "0"),
                      ("--address", "0xffffffffffffffff", "--length", "2")):
            with self.subTest(flags=flags):
                result = self.cli(*args, *flags, code=2)
                self.assertEqual(result["errors"][0]["code"], 2)
        for flags, addresses in (((), [0, 4096]), (("--address", "0"), [0]),
                                 (("--address", "0x1000"), [4096]), (("--address", "4095"), []),
                                 (("--address", "4095", "--length", "2"), [4096])):
            with self.subTest(flags=flags):
                events = self.cli(*args, *flags)["artifacts"][0]["memory"]["events"]
                self.assertEqual([event["address"] for event in events], addresses)
        missing = self.folder / "missing.log"
        self.cli("summary", missing, "--address", "invalid", code=2)
        self.cli("summary", missing, "--address", "0", code=3)

    def test_memory(self):
        log = self.folder / "memory.log"
        log.write_text("[memory] map anon 0x100+0x20\n[memory] unmap 0x200+0x30\n")
        result = self.cli("analyze", log, "--address", "0x103")
        self.assertEqual(result["artifacts"][0]["memory"]["operations"], {"map anon": 1})

        for encoding in ("utf-16", "utf-32"):
            log.write_text("[memory] map anon 0x100+0x20\n", encoding=encoding)
            result = self.cli("analyze", log, "--address", "0x103")
            self.assertEqual(result["artifacts"][0]["memory"]["operations"], {"map anon": 1})

    def test_headless(self):
        program = "import sys;sys.modules['tkinter']=None;sys.path.insert(0,sys.argv[1]);import diagnostics;sys.exit(diagnostics.diagnostics_main(['summary',sys.argv[2],'--json']))"
        result = subprocess.run([sys.executable, "-c", program, str(TOOLS), str(self.trace)],
                                capture_output=True, timeout=60, check=True)
        self.assertEqual(json.loads(result.stdout)["status"], "complete")

    def test_discovery(self):
        script = self.folder / "unknown.py"
        script.write_text("raise RuntimeError()\n")
        script.with_suffix(".diagnostic.json").write_text(json.dumps(
            dict(version=1, description="test", inputs=["a"], parameters=[], outputs=["b"])))
        self.assertEqual(engine.registry_entry(script)["inputs"], ["a"])
        self.assertEqual(engine.registry_entry(script)["status"], "inspection only")

    def test_capture(self):
        out = self.folder / "capture"
        args = ["capture", "--exe", sys.executable, "--output", out, "--cwd", self.folder, "--arg=-c",
                "--arg=import os,sys;print(sys.argv[1],os.environ['APS5_TRACE_SECONDS']);print('x'*200000)",
                "--arg=one two & three"]
        self.cli(*args, code=7)
        self.assertIn("one two & three 0:30", (out / "stdout.log").read_text())
        self.cli(*args, code=3)
        self.cli("capture", "--exe", sys.executable, "--arg=-c", "--arg=raise SystemExit(8)",
                 "--output", self.folder / "failed", code=5)

    def test_validation_handoff(self):
        import diagnostics
        import threading

        for mode in ("cancel", "timeout"):
            folder = self.folder / mode
            cancel = self.folder / (mode + ".stop")
            options = diagnostics.arguments(["capture", "--exe", sys.executable, "--output", str(folder),
                                             "--timeout", "1", "--cancel-file", str(cancel)])
            stopped = threading.Event()
            entered = threading.Event()
            released = threading.Event()
            child = mock.Mock()
            child.poll.return_value = None
            child.terminate.side_effect = stopped.set

            def launch(*args, **kwargs):
                (folder / "aps5-summary.jsonl").touch()
                return child

            def inspect(*args, **kwargs):
                entered.set()
                if mode == "cancel":
                    cancel.touch()
                if not stopped.wait(3):
                    raise AssertionError("readiness blocked termination")
                released.set()
                return {"state": "invalid"}

            with mock.patch.object(engine.subprocess, "Popen", side_effect=launch), mock.patch.object(
                    engine.capture, "inspect_capture", side_effect=inspect) as probe, mock.patch.object(
                    engine, "time", time=lambda: 0, monotonic=lambda: 2 if mode == "timeout" and entered.is_set() else 0):
                with self.assertRaises(engine.DiagnosticError) as caught:
                    engine.launch_capture(options)
                self.assertEqual(caught.exception.code, 6)
                self.assertIn("cancelled" if mode == "cancel" else "timed out", str(caught.exception))
                self.assertTrue(released.wait(3))
                self.assertTrue(probe.call_args.kwargs["metadata_only"])
                child.terminate.assert_called_once()
                child.wait.assert_called_once()

    def test_capture_links(self):
        linked = self.folder / "linked"
        target = self.folder / "target"
        target.mkdir()
        if os.name == "nt":
            subprocess.run(["cmd", "/c", "mklink", "/J", linked, target], check=True, capture_output=True)
        else:
            linked.symlink_to(target, target_is_directory=True)
        self.cli("capture", "--exe", sys.executable, "--output", linked / "result", "--arg=-V", code=3)
        self.assertFalse((target / "result").exists())

    def test_native_window(self):
        from test_performance_capture import CaptureFixture
        fixture = CaptureFixture()
        fixture.setUp()
        self.addCleanup(fixture.tearDown)
        fixture.write_summary()
        fixture.write_trace()
        output = self.folder / "native"
        program = """
import gzip, json, os, pathlib
pid = os.getpid()
out = pathlib.Path(os.environ['APS5_TRACE_DIR'])
summary = json.loads(pathlib.Path("aps5-summary.jsonl").read_text())
trace = json.loads(gzip.decompress(pathlib.Path(summary['trace']).read_bytes()))
for event in trace['traceEvents']:
    event['pid'] = pid
summary['trace'] = f"aps5-trace-native123-{pid}.json.gz"
(out / summary['trace']).write_bytes(gzip.compress(json.dumps(trace).encode()))
(out / 'aps5-summary.jsonl').write_text(json.dumps(summary) + chr(10))
"""
        result = self.cli("capture", "--exe", sys.executable, "--arg=-c", "--arg=" + program,
                          "--cwd", fixture.directory, "--output", output, "--profile", "frames",
                          "--delay", "3", "--duration", "2")
        self.assertEqual(result["state"], "complete")

    def test_omission_paths(self):
        result = engine.bounded({"a/b": [1, 2], "a": {"b": [1, 2, 3]}}, 1)
        self.assertEqual(result["omitted"], {"/a~1b": 1, "/a/b": 2})

    def test_audio_graph(self):
        log = self.folder / "audio.log"
        log.write_text("[audioout] port 1: device 3 did not drain in 200 ms\n" * 2)
        self.assertEqual(self.cli("analyze", log)["findings"][0]["evidence"]["lines"], 2)
        graph = self.folder / "graph.json"
        graph.write_text(json.dumps(dict(version=1, total_calls=0, dropped_callsite_events=0, edges=[])))
        self.assertEqual(self.cli("analyze", graph)["artifacts"][0]["kind"], "graph")
        compressed = graph.with_suffix(".json.gz")
        compressed.write_bytes(gzip.compress(graph.read_bytes()))
        graph = compressed
        self.assertEqual(self.cli("analyze", graph)["artifacts"][0]["kind"], "graph")

    def test_gui_failed_comparison_clears_export(self):
        try:
            import diagnostics_gui as gui
        except ImportError as error:
            self.skipTest(str(error))
        window = gui.Window.__new__(gui.Window)
        window.child = None
        window.closing = False
        window.inbox = gui.queue.Queue()
        window.path = mock.Mock(get=mock.Mock(return_value="base.json"))
        window.tabs = mock.Mock(index=mock.Mock(return_value=2))
        window.safe = mock.Mock(get=mock.Mock(return_value=False))
        for name in ("status", "progress", "root", "section", "details", "overview", "raw", "populate", "display"):
            setattr(window, name, mock.Mock())
        tool = {"name": "tool", "status": "available"}
        export = self.folder / "result.json"
        with mock.patch.object(gui.subprocess, "Popen") as spawn, mock.patch.object(gui.threading, "Thread"), \
                mock.patch.object(gui.filedialog, "asksaveasfilename", return_value=str(export)) as save:
            for outcome in ("error", "cancel", "launch"):
                with self.subTest(outcome=outcome):
                    window.display.reset_mock()
                    window.report = {"comparisons": [{"candidate": "old.json"}]}
                    window.evidence_rows = [{"subject": "old"}]
                    window.tools = [tool, {"status": "output"}]
                    spawn.side_effect = OSError("launch failed") if outcome == "launch" else None
                    window.start("compare", window.path.get(), "new.json")
                    if outcome == "cancel":
                        window.cancel()
                        window.child.terminate.assert_called_once_with()
                        window.child.communicate.return_value = (b"", b"")
                        window.collect()
                        window.finish()
                    elif outcome == "error":
                        window.inbox.put({"status": "error", "errors": ["invalid new.json"]})
                        window.finish()
                    window.export()
                    save.assert_not_called()
                    self.assertFalse(export.exists())
                    self.assertEqual(window.tools, [tool])
                    self.assertEqual(window.evidence_rows, [])
                    window.path.set.assert_not_called()
                    for viewer in (window.overview, window.raw):
                        window.display.assert_any_call(viewer, {})
            spawn.side_effect = None
            window.start("compare", window.path.get(), "retry.json")
            result = {"status": "complete", "comparisons": [{"candidate": "retry.json"}]}
            window.inbox.put(result)
            window.finish()
            window.export()
            self.assertEqual(json.loads(export.read_text()), result)

    def test_timeout_cancel(self):
        for name, flags in (("cancel", ["--cancel-file", self.trace]), ("timeout", ["--timeout", "0.3"])):
            out = self.folder / name
            self.cli("capture", "--exe", sys.executable, "--arg=-c", "--arg=import time,pathlib;time.sleep(1);"
                     "pathlib.Path('orphan').touch()", "--cwd", self.folder, "--output", out, *flags, code=6)
        self.assertFalse((self.folder / "cancel").exists())
        time.sleep(1.2)
        self.assertFalse((self.folder / "orphan").exists())

    def test_gui_completion(self):
        try:
            import diagnostics_gui as gui
        except ImportError as error:
            self.skipTest(str(error))
        window = gui.Window.__new__(gui.Window)
        window.inbox = gui.queue.Queue()
        window.child = mock.Mock()
        window.child.communicate.side_effect = OSError("pipe failed")
        window.collect()
        result = window.inbox.get_nowait()
        self.assertEqual(result["status"], "error")
        self.assertIn("pipe failed", result["errors"])
        window.operation = "capture"
        window.signal = self.folder / "stop"
        window.child.reset_mock()
        window.collect()
        self.assertTrue(window.signal.exists())
        window.child.kill.assert_not_called()
        self.assertEqual(window.inbox.get_nowait()["status"], "error")
        window.child.communicate.side_effect = None
        window.child.communicate.return_value = (b"[]", b"")
        window.collect()
        self.assertEqual(window.inbox.get_nowait()["status"], "error")
        window.fields = {"Output (new)": mock.Mock()}
        window.fields["Output (new)"].get.return_value = str(self.folder / "future")
        window.path = mock.Mock()
        window.path.get.return_value = str(self.trace)
        window.status = mock.Mock()
        with mock.patch.object(gui.webbrowser, "open") as opened:
            window.open_output()
            opened.assert_called_once_with(self.folder.as_uri())
        window.full = mock.Mock()
        window.full.get.return_value = True
        window.budget = mock.Mock(return_value=[])
        window.start = mock.Mock()
        window.analyze()
        window.start.assert_called_once_with("analyze", str(self.trace), "--full")

    def test_gui_retains_capture_process_notice(self):
        try:
            import diagnostics_gui as gui
        except ImportError as error:
            self.skipTest(str(error))
        window = gui.Window.__new__(gui.Window)
        window.inbox = gui.queue.Queue()
        window.child = None
        window.closing = False
        window.tools = []
        for name in ("root", "path", "step", "guide", "status", "progress", "section", "raw", "details",
                     "overview", "tabs", "full", "populate"):
            setattr(window, name, mock.Mock())
        window.path.get.return_value = str(self.folder)
        window.status.get.side_effect = lambda: window.status.set.call_args.args[0]
        window.budget = mock.Mock(return_value=[])
        with mock.patch.object(gui.subprocess, "Popen") as launch, mock.patch.object(gui.threading, "Thread"):
            for running, outcome in ((True, "complete"), (True, "failed"), (True, "launch failed"), (False, "complete")):
                window.start("capture", "--exe", "app", "--output", str(self.folder))
                launch.side_effect = OSError(outcome) if outcome == "launch failed" else None
                window.inbox.put({"status": "complete", "pid": 123, "process_left_running": running})
                window.finish()
                self.assertEqual(window.operation, "analyze")
                launch.side_effect = None
                if outcome != "launch failed":
                    self.assertEqual("123" in window.status.get(), running)
                    result = {"status": "error", "errors": [outcome]} if outcome == "failed" else {"status": "complete"}
                    window.inbox.put(result)
                    window.finish()
                status = window.status.get()
                self.assertEqual("Process 123 was running when recording ended." in status, running)
                self.assertIn(outcome, status)
                window.analyze()
                window.inbox.put({"status": "complete"})
                window.finish()
                self.assertEqual(window.status.get(), "complete")

    @unittest.skipUnless(os.environ.get("DIAGNOSTICS_GUI_TEST"), "requires a desktop")
    def test_gui(self):
        import diagnostics_gui
        root = diagnostics_gui.tk.Tk()
        root.withdraw()
        self.addCleanup(root.destroy)
        window = diagnostics_gui.Window(root)
        root.clipboard_clear = mock.Mock()
        root.clipboard_append = mock.Mock()
        for action in ("startup", "analyze", "summary", "show_guide", "run_guide_step"):
            window.path.set(str(self.trace))
            if action == "analyze":
                window.full.set(True)
            if action == "summary":
                self.assertEqual(window.analyzed, (str(self.trace), window.budget()))
            if action != "startup":
                getattr(window, action)()
            deadline = time.monotonic() + 60
            while window.child and time.monotonic() < deadline:
                root.update()
                time.sleep(.02)
            self.assertIsNone(window.child)
        self.assertEqual(window.tabs.index("current"), 2)
        self.assertIn(window.step.get(), window.details.get("1.0", "end"))
        self.assertIn("investigations", window.guide.get("1.0", "end"))
        with mock.patch.object(window, "start") as start:
            window.run_guide_step()
            start.assert_called_once_with("analyze", str(self.trace), "--section", window.step.get())
            window.path.set("different")
            window.run_guide_step()
            self.assertEqual(start.call_count, 1)
            window.path.set(str(self.trace))
        self.assertIn("errors_omitted", window.guide.get("1.0", "end"))
        self.assertIn("advice_omitted", window.guide.get("1.0", "end"))
        window.tabs.select(0)
        window.copy_row()
        root.clipboard_append.assert_called_once()
        window.section.set("cpu")
        window.show_section()
        self.assertIn("presenter", window.details.get("1.0", "end"))
        export = self.folder / "export.json"
        with mock.patch.object(diagnostics_gui.filedialog, "asksaveasfilename", return_value=str(export)):
            window.export()
        self.assertEqual(json.loads(export.read_text())["schema_version"], 1)
        self.assertTrue(window.tools)
        self.assertEqual(window.report["artifacts"][0]["performance"]["frames"], 2)
        root.clipboard_append.assert_called_once()
        window.tabs.select(3)
        key = window.extra.get_children()[0]
        window.extra.selection_set(key)
        expected = window.extra.data[key]
        window.show_selection()
        window.copy_row()
        self.assertEqual(json.loads(root.clipboard_append.call_args.args[0]), engine.sanitize([expected]))
        window.copy_row(True)
        self.assertEqual(json.loads(root.clipboard_append.call_args.args[0]), engine.sanitize([expected["name"]]))
        with mock.patch.object(diagnostics_gui.subprocess, "Popen", side_effect=OSError("failed")):
            window.analyze()
        self.assertIsNone(window.analyzed)
        for viewer in (window.overview, window.raw):
            self.assertEqual(json.loads(viewer.get("1.0", "end")), {})
        window.report["omitted"] = {"/findings": 5}
        with mock.patch.object(window, "start") as start:
            window.summary()
            start.assert_called_once_with("summary", str(self.trace))


@unittest.skipUnless(os.environ.get("DIAGNOSTICS_GUI_TEST"), "requires a desktop")
class DiagnosticsTableTests(unittest.TestCase):
    def setUp(self):
        import diagnostics_gui as gui
        root = gui.tk.Tk()
        root.withdraw()
        self.addCleanup(root.destroy)
        with mock.patch.object(gui.Window, "start"):
            self.window = gui.Window(root)
        root.update_idletasks()

    def test_gui_sort_full_values(self):
        window = self.window
        window.report = {"findings": [dict(subject=name, evidence={"detail": "x" * 500 + name})
                                      for name in ("Bravo", "Alpha")]}
        window.populate()
        tree = window.table
        first, second = tree.get_children()
        self.assertEqual(tree.set(first, "evidence"), tree.set(second, "evidence"))
        window.sort(tree, "evidence")
        self.assertEqual(tree.get_children(), (second, first))
        window.sort(tree, "evidence")
        self.assertEqual(tree.get_children(), (first, second))

    def test_gui_filter_text(self):
        window = self.window
        window.tools = [dict(name="Inspector", description=r'Samples\Résumé "One"', status="available")]
        window.report = {"findings": [dict(id="hidden", subject="paint", evidence={"calls": 42})]}
        for query, tree in ((r"samples\résumé", window.extra), ('Résumé "one"', window.extra),
                            ("'calls': 42", window.table), ("hidden", window.table)):
            with self.subTest(query=query):
                window.filter.set(query)
                self.assertEqual(len(tree.get_children()), 1)
        window.filter.set("unmatched")
        self.assertFalse(window.table.get_children() or window.extra.get_children())

    def test_gui_filter_keeps_sort(self):
        window = self.window
        names = ["item B", "item C", "item A", "other"]
        window.report = {"findings": [dict(subject=name) for name in names]}
        window.tools = [dict(name=name, status="available") for name in names]
        window.populate()
        window.sort(window.table, "subject")
        window.sort(window.extra, "name")
        window.sort(window.extra, "name")
        for query in ("item", ""):
            window.filter.set(query)
            expected = sorted(name for name in names if query in name)
            self.assertEqual([window.table.set(k, "subject") for k in window.table.get_children()], expected)
            self.assertEqual([window.extra.set(k, "name") for k in window.extra.get_children()], expected[::-1])

    def test_gui_filter_keeps_selection(self):
        window = self.window
        rows = [dict(subject=name, id=i) for i, name in enumerate(("paint", "resize", "paint"))]
        window.report = {"findings": rows}
        window.populate()
        window.tabs.select(1)
        tree = window.table
        _, hidden, chosen = tree.get_children()
        tree.selection_set(hidden, chosen)
        tree.focus(chosen)
        window.filter.set("paint")
        self.assertEqual(window.selection(), [rows[2]])
        self.assertIs(tree.data[tree.focus()], rows[2])
        window.filter.set("")
        self.assertEqual(window.selection(), [rows[2]])
        window.report = {"findings": [row.copy() for row in rows]}
        window.populate()
        self.assertEqual(window.selection(), [])
        self.assertFalse(tree.focus())

    def test_gui_row_details(self):
        window = self.window
        window.tools = [dict(name=name, status="available") for name in ("first", "second")]
        window.populate()
        tree = window.extra
        first, second = tree.get_children()
        for i, region in enumerate(("heading", "nothing", "cell"), 1):
            with self.subTest(region=region), mock.patch.object(tree, "identify_region", return_value=region), \
                    mock.patch.object(tree, "identify_row", return_value=second if region == "cell" else ""):
                window.tabs.select(3)
                tree.selection_set(first)
                for stamp in (i * 1000, i * 1000 + 100):
                    tree.event_generate("<ButtonPress-1>", x=5, y=5, time=stamp)
                    tree.event_generate("<ButtonRelease-1>", x=5, y=5, time=stamp + 20)
                self.assertEqual(window.tabs.index("current"), 2 if region == "cell" else 3)
                if region == "cell":
                    self.assertEqual(json.loads(window.details.get("1.0", "end")), [window.tools[1]])

    def test_gui_reports_shortened_details(self):
        window = self.window
        row = dict(name="sample", status="output", value="")
        padding = 250000 - len(json.dumps([row], indent=2))
        for extra in (0, 1):
            with self.subTest(extra=extra):
                row["value"] = "é" * (padding + extra)
                window.tools = [row]
                window.populate()
                window.tabs.select(3)
                window.extra.selection_set(window.extra.get_children())
                window.show_selection()
                full = json.dumps([row], indent=2, ensure_ascii=False)
                notice = "Showing the first 250,000 of 250,001 characters.\n\n" if extra else ""
                self.assertEqual(window.details.get("1.0", "end-1c"), notice + full[:250000])


if __name__ == "__main__":
    unittest.main()
