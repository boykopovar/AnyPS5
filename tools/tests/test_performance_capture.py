import copy
import errno
import gzip
import hashlib
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import performance_capture


class CaptureFixture(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.directory = Path(self.temporary.name).resolve()
        self.summary = {
            "commit": "native123", "dirty": False,
            "env": {"APS5_TRACE_FRAMES": "3:2", "APS5_TRACE_DIR": "<path>", "APS5_DRAW_PIPELINE": "1"},
            "gpu": "GPU", "driver": "Driver", "os": "OS", "resolution": "1920x1080",
            "title_id": "PPSA00001", "title": "Fixture", "content_version": "01.000.000",
            "window": {"spec": "frames 3:2", "first_present": 3, "ms": 40.0}, "presents": 2,
            "frame_ms": {"p50": 20.0, "p90": 20.0, "p99": 20.0, "max": 20.0},
            "gpu_busy_ms_per_present": 5.0, "worker_busy_pct": {}, "phase_totals_ms": {},
            "top_phases_ms_per_frame": {}, "trace_dropped": False,
            "trace": "aps5-trace-native123-42.json.gz",
        }
        self.trace = {"traceEvents": [
            {"name": "process_name", "ph": "M", "ts": 0.0, "pid": 42, "tid": 0, "args": {"name": "AnyPS5"}},
            {"name": "thread_name", "ph": "M", "ts": 0.0, "pid": 42, "tid": 1, "args": {"name": "presenter"}},
            {"name": "Driver.Present", "ph": "X", "ts": -10.0, "dur": 20.0, "pid": 42, "tid": 1},
            {"name": "present", "ph": "i", "ts": 0.0, "pid": 42, "tid": 1, "args": {"present": 3}},
            {"name": "present", "ph": "i", "ts": 20000.0, "pid": 42, "tid": 1, "args": {"present": 4}},
        ]}
        self.summary_path = self.directory / "aps5-summary.jsonl"
        self.trace_path = self.directory / self.summary["trace"]

    def tearDown(self):
        self.temporary.cleanup()

    def write_summary(self, summary=None, raw=None):
        if raw is None:
            raw = (json.dumps(self.summary if summary is None else summary) + "\n").encode()
        self.summary_path.write_bytes(raw)
        return raw

    def write_trace(self, document=None, raw=None):
        if raw is None:
            raw = gzip.compress(json.dumps(self.trace if document is None else document).encode())
        self.trace_path.write_bytes(raw)
        return raw

    def capture_fixture(self, kind="frames", window=(3, 2), title_id="PPSA00001", content_version="01.000.000", metadata_only=False):
        return performance_capture.inspect_capture(self.directory, kind, window, title_id, content_version, metadata_only)


class WindowParsing(unittest.TestCase):
    def test_valid_windows(self):
        maximum = performance_capture.UINT64_MAX
        for text, expected in (("0:1", (0, 1)), ("0003:0002", (3, 2)),
                               (f"{maximum}:{maximum}", (maximum, maximum))):
            with self.subTest(text=text):
                self.assertEqual(performance_capture.parse_window(text), expected)

    def test_invalid_windows(self):
        for value in ("", "1", "1:0", "-1:2", "1:-2", "1:2:3", "1.0:2", " 1:2", "1:2\n", "\u0661:2",
                      f"{2**64}:1", f"0:{2**64}", None, (1, 2)):
            with self.subTest(value=value), self.assertRaises(ValueError):
                performance_capture.parse_window(value)

    def test_invalid_windows_name_the_rule_they_break(self):
        maximum = performance_capture.UINT64_MAX
        for value, message in (("1.0:2", "window must be <start>:<length> in whole decimal numbers"),
                               (None, "window must be <start>:<length> in whole decimal numbers"),
                               ("1" * 21 + ":1", "window start and length must fit uint64"),
                               ("0:" + "9" * 21, "window start and length must fit uint64"),
                               (f"{maximum + 1}:1", "window start must fit uint64 and length must be between 1 and uint64 max"),
                               ("1:0", "window start must fit uint64 and length must be between 1 and uint64 max")):
            with self.subTest(value=value):
                with self.assertRaises(ValueError) as raised:
                    performance_capture.parse_window(value)
                self.assertEqual(str(raised.exception), message)


class CaptureEnvironment(unittest.TestCase):
    def test_pad_recording_is_removed_while_replay_is_retained(self):
        for inherited, recipe in (({"APS5_PAD_RECORD": "out.pad"}, {}), ({}, {"aps5_pad_record": "out.pad"})):
            with self.subTest(inherited=inherited, recipe=recipe):
                child, removed = performance_capture.clean_environment(
                    inherited, {**recipe, "APS5_PAD_REPLAY": "scene.pad"}, ".", "seconds", (0, 3))
                self.assertEqual(set(removed), set(inherited) | set(recipe))
                self.assertTrue(child.keys().isdisjoint(removed))
                self.assertEqual(child["APS5_PAD_REPLAY"], "scene.pad")

    def test_bda_write_statistics_switch_is_removed_even_when_zero(self):
        base = {"APS5_BDA_WRITE_STATS": "0", "APS5_BDA_EXECUTION_TRACE": "1"}
        recipe = {"aps5_bda_write_stats": "1"}
        environment, removed = performance_capture.clean_environment(base, recipe, ".", "seconds", (30, 10))
        self.assertEqual(set(removed), {"APS5_BDA_WRITE_STATS", "aps5_bda_write_stats"})
        self.assertNotIn("APS5_BDA_WRITE_STATS", environment)
        self.assertNotIn("aps5_bda_write_stats", environment)
        self.assertEqual(environment["APS5_BDA_EXECUTION_TRACE"], "1")
        self.assertTrue(performance_capture.instrumentation_name("aps5_bda_write_stats"))

    def test_graphics_diagnostics_are_removed_without_disabling_bindless_images(self):
        base = {"APS5_BINDLESS_IMAGES": "1", "APS5_BINDLESS_STATS": "1"}
        recipe = {"APS5_LOG_PIPELINE_BUILD_START": "0"}
        child, removed = performance_capture.clean_environment(base, recipe, ".", "frames", (3, 2))
        self.assertEqual(removed, ["APS5_BINDLESS_STATS", "APS5_LOG_PIPELINE_BUILD_START"])
        self.assertTrue(child.keys().isdisjoint(removed))
        self.assertEqual(child["APS5_BINDLESS_IMAGES"], "1")

    def test_logging_overrides_are_removed_from_inherited_and_recipe_settings(self):
        base = {"APS5_LOG_SYNC": "0", "APS5_SAVEDATA_TRACE": "1"}
        recipe = {"aps5_log_timestamps": "1", "aps5_log_sync": "1"}
        environment, removed = performance_capture.clean_environment(base, recipe, ".", "seconds", (30, 10))
        self.assertEqual(set(removed), set(base) | set(recipe))
        self.assertTrue(environment.keys().isdisjoint(removed))
        self.assertEqual(environment["APS5_TRACE_SECONDS"], "30:10")

    def test_performance_excludes_pipeline_recording_and_skip_dump_overrides(self):
        overrides = {"APS5_PIPELINE_INPUTS": "1", "APS5_SKIP_REQUEST_DUMPS": "-1"}
        for base, recipe in ((overrides, {}), ({}, {name.lower(): value for name, value in overrides.items()})):
            with self.subTest(base=base, recipe=recipe):
                child, removed = performance_capture.clean_environment(
                    base, {**recipe, "APS5_PIPELINE_INPUTS_MAX_MIB": "64"}, ".", "frames", (3, 2))
                self.assertEqual(set(removed), set(base) | set(recipe))
                self.assertTrue(child.keys().isdisjoint(removed))
                self.assertEqual(child["APS5_PIPELINE_INPUTS_MAX_MIB"], "64")

    def test_videoout_telemetry_is_removed_from_inherited_and_recipe_settings(self):
        base = {"APS5_VIDEOOUT_TELEMETRY_DIR": "diagnostics"}
        recipe = {"aps5_videoout_flip_timing": "601:600"}
        environment, removed = performance_capture.clean_environment(base, recipe, ".", "seconds", (30, 10))
        self.assertEqual(set(removed), set(base) | set(recipe))
        self.assertTrue(environment.keys().isdisjoint(removed))
        self.assertEqual(environment["APS5_TRACE_SECONDS"], "30:10")

    def test_environment_isolated(self):
        base = {"PATH": "runtime", "APS5_PROFILE_GPU": "0", "APS5_TRACE_SECONDS": "1:2",
                "APS5_DUMP_FRAMES": "0", "APS5_SAMPLE_WORKER": "1", "aps5_trace_events": "100",
                "ANYPS5_LOG_FILE": "runtime.log"}
        extra = {"APS5_CAPTURE_INPUTS": "1", "APS5_PIPELINE_STATS": "1", "APS5_TRACE_FRAMES": "0:1"}
        before = (base.copy(), extra.copy())
        environment, removed = performance_capture.clean_environment(base, extra, ".", "frames", (3, 2))
        self.assertEqual(environment, {"PATH": "runtime", "APS5_TRACE_FRAMES": "3:2", "APS5_TRACE_DIR": str(Path.cwd().resolve())})
        self.assertEqual(set(removed), (set(base) | set(extra)) - {"PATH"})
        self.assertEqual((base, extra), before)

    def test_runtime_environment_retained(self):
        runtime = {"APS5_DRAW_PIPELINE": "1", "APS5_NO_WORDWISE_CAPTURE": "1", "APS5_NO_GPU_DUMP": "1",
                   "ANYPS5_SHADER_CACHE_DIR": "cache", "ANYPS5_NO_SHADER_CACHE": "0", "HOME": "saves",
                   "MESA_SHADER_CACHE_DIR": "driver-cache", "VK_ICD_FILENAMES": "driver", "APS5_PAD_INPUT_FILE": "input",
                   "ANYPS5_LOG_DIR": "unrecognized-untouched"}
        child, removed = performance_capture.clean_environment(runtime, {"APS5_DRAW_PIPELINE": "2"}, ".", "seconds", (30, 30))
        self.assertEqual({key: child[key] for key in runtime}, {**runtime, "APS5_DRAW_PIPELINE": "2"})
        self.assertEqual(removed, [])
        self.assertEqual(child["APS5_TRACE_SECONDS"], "30:30")
        child, _ = performance_capture.clean_environment(os.environ, {}, ".", "frames", (0, 1))
        self.assertEqual(child["APS5_TRACE_FRAMES"], "0:1")

    def test_invalid_environment(self):
        for base, extra, kind, window in (({"BAD\x00": "x"}, {}, "frames", (1, 2)),
                                           ({}, {"A": None}, "frames", (1, 2)),
                                           ({}, {}, "other", (1, 2)), ({}, {}, "frames", (True, 1))):
            with self.subTest(base=base, extra=extra, kind=kind), self.assertRaises(ValueError):
                performance_capture.clean_environment(base, extra, ".", kind, window)

    def test_invalid_environment_names_the_rule_it_breaks(self):
        for base, extra, kind, window, message in (
                ({}, {}, "other", (1, 2), "window kind must be frames or seconds"),
                ({}, {}, "frames", (True, 1), "window must contain its parsed start and length"),
                ({}, {}, "seconds", (1, 2, 3), "window must contain its parsed start and length"),
                ({}, {}, "frames", (1, 0), "window start must fit uint64 and length must be between 1 and uint64 max"),
                ([("PATH", "runtime")], {}, "frames", (1, 2), "environment must map names to strings"),
                ({}, {"A=B": "x"}, "frames", (1, 2), "environment must contain valid string names and values"),
                ({}, {"A": "x\x00"}, "frames", (1, 2), "environment must contain valid string names and values")):
            with self.subTest(base=base, extra=extra, kind=kind, window=window):
                with self.assertRaises(ValueError) as raised:
                    performance_capture.clean_environment(base, extra, ".", kind, window)
                self.assertEqual(str(raised.exception), message)


class CompletedCapture(CaptureFixture):
    def test_scripted_pad_performance_phase_accepts_launcher_recording(self):
        import title_run

        child, _ = performance_capture.clean_environment({}, {}, self.directory, "frames", (3, 2))
        session = mock.Mock()
        session.process.pid = 42
        session.images = {}
        session.exit_code.return_value = 0
        session.alive.side_effect = [True, False]
        pad = {"after_s": 0, "events": [{"at_ms": 0, "hold_ms": 200, "buttons": ["cross"]}]}

        def launch(command, work, env, *args, **kwargs):
            recording = Path(env["APS5_PAD_RECORD"])
            self.assertEqual(recording, self.directory / "pad-record.txt")
            recording.write_text("APS5_PAD_RECORDING 1\n0 0 128 128 128 128 0 0\n", encoding="utf-8")
            self.summary["env"].update(env)
            self.write_summary()
            self.write_trace()
            return session

        capture = (self.directory, "frames", (3, 2), "PPSA00001", "01.000.000")
        with mock.patch.object(title_run, "Session", side_effect=launch):
            result = title_run.performance_phase(self.directory / "app", self.directory, child, mock.Mock(), 5, pad, capture)
        self.assertEqual(result["state"], "complete", result)
        self.assertIsNotNone(result["pad_queued_s"])

    def test_missing_and_partial_pending(self):
        self.assertEqual(self.capture_fixture()["state"], "pending")
        raw = self.write_summary()
        self.summary_path.write_bytes(raw[:-1])
        self.assertEqual(self.capture_fixture()["state"], "pending")
        self.write_summary()
        self.assertEqual(self.capture_fixture()["state"], "pending")
        self.assertEqual(self.capture_fixture(metadata_only=True)["state"], "pending")
        trace = self.write_trace()
        self.trace_path.write_bytes(trace[:-5])
        self.assertEqual(self.capture_fixture()["state"], "pending")
        with mock.patch.object(performance_capture, "validate_trace", side_effect=AssertionError("metadata polling parsed trace")), \
                mock.patch.object(performance_capture, "read_regular", wraps=performance_capture.read_regular) as reads:
            result = self.capture_fixture(metadata_only=True)
        self.assertEqual(result["state"], "ready", result)
        self.assertEqual(result["native_summary"], self.summary)
        self.assertEqual(result["process_id"], 42)
        self.assertNotIn("artifacts", result)
        self.assertEqual([call.args[0].name for call in reads.call_args_list], ["aps5-summary.jsonl"])

    def test_complete_pair_without_screenshots(self):
        summary_raw, trace_raw = self.write_summary(), self.write_trace()
        result = self.capture_fixture()
        self.assertEqual(result["state"], "complete", result)
        self.assertEqual(result["native_summary"], self.summary)
        self.assertEqual(result["completeness"], {"events": "complete", "totals": "complete"})
        self.assertEqual(result["process_id"], 42)
        for kind, raw in (("summary", summary_raw), ("trace", trace_raw)):
            self.assertEqual(result["artifacts"][kind]["bytes"], len(raw))
            self.assertEqual(result["artifacts"][kind]["sha256"], hashlib.sha256(raw).hexdigest())
        self.assertEqual(self.summary_path.read_bytes(), summary_raw)
        self.assertEqual(self.trace_path.read_bytes(), trace_raw)
        self.summary["env"] = {"APS5_TRACE_SECONDS": "30:1", "APS5_TRACE_DIR": "<path>"}
        self.summary["window"] = {"spec": "seconds 30:1", "first_present": 3, "ms": 1000.0}
        self.summary["dirty"] = None
        self.write_summary()
        result = self.capture_fixture("seconds", (30, 1))
        self.assertEqual(result["state"], "complete", result)
        self.assertIsNone(result["native_summary"]["dirty"])
        self.assertTrue(result["warnings"])

    def test_native_identity_mismatch(self):
        self.write_trace()
        for field, value in (("title_id", "PPSA99999"), ("content_version", "02.000.000"), ("commit", "other")):
            with self.subTest(field=field):
                summary = {**self.summary, field: value}
                self.write_summary(summary)
                self.assertEqual(self.capture_fixture()["state"], "invalid")
        summary = copy.deepcopy(self.summary)
        summary["window"]["spec"] = "frames 0:2"
        self.write_summary(summary)
        self.assertEqual(self.capture_fixture()["state"], "invalid")
        summary = copy.deepcopy(self.summary)
        summary["window"]["first_present"] = 4
        self.write_summary(summary)
        self.assertEqual(self.capture_fixture()["state"], "invalid")
        self.summary.pop("title_id")
        self.summary.pop("content_version")
        self.write_summary()
        self.assertEqual(self.capture_fixture(title_id=None, content_version=None)["state"], "complete")


class InvalidSummaries(CaptureFixture):
    def test_instrumentation_rejected(self):
        self.write_trace()
        for name, value in (("APS5_PROFILE_GPU", "0"), ("APS5_TRACE_BENCH", "0"), ("APS5_TRACE_SUMMARY_EVERY", "0"),
                            ("APS5_DUMP_FRAMES", "0"), ("APS5_SAMPLE_WORKER", "0"), ("APS5_FRAME_CAPTURE", "0"),
                            ("APS5_PIPELINE_INPUTS", "1"), ("APS5_SKIP_REQUEST_DUMPS", "-1"),
                            ("APS5_PIPELINE_STATS", "0"), ("ANYPS5_LOG_FILE", "0"),
                            ("APS5_BINDLESS_STATS", "1"), ("APS5_LOG_PIPELINE_BUILD_START", "0"),
                            ("APS5_LOG_SYNC", "0"), ("APS5_LOG_TIMESTAMPS", "1"), ("APS5_SAVEDATA_TRACE", "1"),
                            ("APS5_VIDEOOUT_TELEMETRY_DIR", "<path>"), ("APS5_VIDEOOUT_FLIP_TIMING", "601:600")):
            with self.subTest(name=name):
                summary = copy.deepcopy(self.summary)
                summary["env"][name] = value
                self.write_summary(summary)
                result = self.capture_fixture()
                self.assertEqual(result["state"], "invalid")
                self.assertIn(name, result["reason"])

    def test_invalid_summary(self):
        self.write_trace()
        for raw in (b"{}\n", b"[]\n", b"null\n", b'{"commit":"one","commit":"two"}\n', b'{"x":NaN}\n',
                    b'{"x":1e999}\n', b'{"x":\n', b"\xff\n"):
            with self.subTest(raw=raw):
                self.write_summary(raw=raw)
                self.assertEqual(self.capture_fixture()["state"], "invalid")
        for field, value in (("dirty", "false"), ("commit", ""), ("presents", 1), ("phase_totals_ms", {"Draw": -1})):
            with self.subTest(field=field):
                self.write_summary({**self.summary, field: value})
                self.assertEqual(self.capture_fixture()["state"], "invalid")

    def test_duplicate_summary_and_trace(self):
        raw = self.write_summary()
        self.write_trace()
        self.summary_path.write_bytes(raw + raw)
        self.assertEqual(self.capture_fixture()["state"], "invalid")
        self.write_summary()
        (self.directory / "aps5-trace-native123-43.json.gz").write_bytes(self.trace_path.read_bytes())
        self.assertEqual(self.capture_fixture()["state"], "invalid")


class InvalidTraces(CaptureFixture):
    def test_native_window_end_matches_summary(self):
        marker = {"name": "present window end", "ph": "i", "s": "g", "pid": 42, "tid": 1}
        for middle, ends, frame_ms, expected in (
                (20000, [40000.499], 20, "complete"), (20000, [39999], 20, "invalid"),
                (20000, [30000], 20, "invalid"), (20000, [80000], 20, "invalid"),
                (20000, [40000, 40000], 20, "invalid"), (20000, [2000, 40000], 20, "invalid"),
                (5000, [40000], 20, "invalid"), (19999, [40000], 20, "invalid"),
                (40000, [40000], 40, "complete"), (40000, [39999.999], 40, "invalid")):
            with self.subTest(middle=middle, ends=ends):
                self.summary["frame_ms"] = dict.fromkeys(self.summary["frame_ms"], frame_ms)
                self.write_summary()
                events = copy.deepcopy(self.trace["traceEvents"])
                events[-1]["ts"] = middle
                events.extend({**marker, "ts": end} for end in ends)
                self.write_trace({"traceEvents": events})
                self.assertEqual(self.capture_fixture(metadata_only=True)["state"], "ready")
                self.assertEqual(self.capture_fixture()["state"], expected)

    def test_contradictory_thread_names_are_rejected_before_loss_evidence(self):
        self.write_summary()
        def name(value):
            return {"name": "thread_name", "ph": "M", "ts": 0.0, "pid": 42, "tid": 1, "args": {"name": value}}
        for extra, expected in ((name("presenter"), "complete"), (name("gpu"), "invalid")):
            with self.subTest(name=extra["args"]["name"]):
                events = copy.deepcopy(self.trace["traceEvents"])
                events.append(dict(extra))
                self.write_trace({"traceEvents": events})
                result = self.capture_fixture()
                self.assertEqual(result["state"], expected, result.get("reason"))
                if expected == "invalid":
                    self.assertIn("named both 'presenter' and 'gpu'", result["reason"])
    def test_folded_counters_must_carry_one_ms_value(self):
        self.write_summary()
        def folded(args):
            return {"name": "folded", "ph": "C", "ts": 0.0, "pid": 42, "tid": 1, "args": args}
        for args, expected in (({"ms": 0}, "complete"), ({"ms": 0.25}, "complete"),
                               ({"ms": 3, "bytes": 4096}, "invalid"), ({"bytes": 4096}, "invalid"),
                               ({"ms": True}, "invalid"), ({"ms": -1}, "invalid"),
                               ({"ms": float("nan")}, "invalid"), ({"ms": "2"}, "invalid")):
            with self.subTest(args=args):
                events = copy.deepcopy(self.trace["traceEvents"])
                events.append(folded(args))
                self.write_trace({"traceEvents": events})
                result = self.capture_fixture()
                self.assertEqual(result["state"], expected, result.get("reason"))
                if expected == "invalid" and "non-finite" not in result["reason"]:
                    self.assertIn(f"native trace event {len(events) - 1}: folded C event", result["reason"])

    def test_native_frame_times_match_summary(self):
        events = self.trace["traceEvents"]
        del events[-2:]
        elapsed = 0
        for present, duration in enumerate([*range(199, 0, -1), 201], start=3):
            events.append({"name": "present", "ph": "i", "ts": elapsed * 1000, "pid": 42, "tid": 1,
                           "args": {"present": present}})
            elapsed += duration
        events.append({"name": "present window end", "ph": "i", "s": "g", "ts": elapsed * 1000, "pid": 42, "tid": 1})
        self.write_trace()
        self.summary["presents"] = 200
        self.summary["window"] = {"spec": "seconds 0:20", "first_present": 3, "ms": elapsed}
        self.summary["env"] = {"APS5_TRACE_SECONDS": "0:20", "APS5_TRACE_DIR": "<path>"}
        self.summary["frame_ms"] = {"p50": 101, "p90": 181, "p99": 199, "max": 201}
        self.write_summary()
        self.assertEqual(self.capture_fixture("seconds", (0, 20))["state"], "complete")
        for field in self.summary["frame_ms"]:
            with self.subTest(field=field):
                summary = copy.deepcopy(self.summary)
                summary["frame_ms"][field] -= 1
                self.write_summary(summary)
                result = self.capture_fixture("seconds", (0, 20))
                self.assertEqual(result["state"], "invalid")
                self.assertIn("frame_ms." + field, result["reason"])

    def test_invalid_trace(self):
        self.write_summary()
        for raw in (b"not gzip", gzip.compress(b"{}"), gzip.compress(b'{"traceEvents":[],"traceEvents":[]}'),
                    gzip.compress(b'{"traceEvents":[NaN]}'), gzip.compress(b'{"traceEvents":['),
                    gzip.compress(b'{"traceEvents":[]}') + b"trailing"):
            with self.subTest(raw=raw):
                self.write_trace(raw=raw)
                self.assertEqual(self.capture_fixture()["state"], "invalid")
        for field, value in (("pid", 43), ("tid", True), ("args", []), ("ts", float("nan"))):
            with self.subTest(field=field):
                trace = copy.deepcopy(self.trace)
                trace["traceEvents"][0][field] = value
                self.write_trace(trace)
                self.assertEqual(self.capture_fixture()["state"], "invalid")

    def test_pair_present_identity(self):
        self.write_summary()
        for operation in ("count", "range", "timestamp", "origin", "span", "process"):
            with self.subTest(operation=operation):
                trace = copy.deepcopy(self.trace)
                if operation == "count":
                    trace["traceEvents"].pop()
                elif operation == "range":
                    trace["traceEvents"][-1]["args"]["present"] = 5
                elif operation == "timestamp":
                    trace["traceEvents"][-1]["ts"] = -1
                elif operation == "origin":
                    trace["traceEvents"][-2]["ts"] = 1
                elif operation == "span":
                    trace["traceEvents"][-1]["ts"] = 50000
                else:
                    trace["traceEvents"][0]["args"]["name"] = "Other"
                self.write_trace(trace)
                self.assertEqual(self.capture_fixture()["state"], "invalid")


class BoundsAndLinks(CaptureFixture):
    def test_bounded_inputs(self):
        self.write_summary()
        self.write_trace()
        for constant in ("MAX_SUMMARY_BYTES", "MAX_TRACE_BYTES", "MAX_TRACE_JSON_BYTES", "MAX_EVENTS"):
            with self.subTest(constant=constant), mock.patch.object(performance_capture, constant, 1):
                self.assertEqual(self.capture_fixture()["state"], "invalid")
                self.assertEqual(self.capture_fixture(metadata_only=True)["state"],
                                 "invalid" if constant in ("MAX_SUMMARY_BYTES", "MAX_TRACE_BYTES") else "ready")
        for name in ("../escape.json.gz", "C:\\escape.json.gz", "/escape.json.gz", "aps5-trace-other-42.json.gz"):
            with self.subTest(name=name):
                self.write_summary({**self.summary, "trace": name})
                self.assertEqual(self.capture_fixture()["state"], "invalid")
                self.assertEqual(self.capture_fixture(metadata_only=True)["state"], "invalid")

    def test_symlink_and_hardlink_rejected(self):
        self.write_summary()
        self.write_trace()
        original = self.directory / "original"
        original.write_bytes(self.trace_path.read_bytes())
        unsupported = {
            getattr(errno, name, None)
            for name in ("EPERM", "EACCES", "ENOTSUP", "EOPNOTSUPP", "EXDEV", "EMLINK")
        } - {None}
        for symbolic in (False, True):
            with self.subTest(symbolic=symbolic):
                self.trace_path.unlink(missing_ok=True)
                try:
                    if symbolic:
                        self.trace_path.symlink_to(original)
                    else:
                        os.link(original, self.trace_path)
                except (NotImplementedError, OSError) as error:
                    if symbolic or isinstance(error, NotImplementedError) or error.errno in unsupported or getattr(error, "winerror", None) in (1, 5):
                        continue
                    raise
                self.assertEqual(self.capture_fixture()["state"], "invalid")
                self.assertEqual(self.capture_fixture(metadata_only=True)["state"], "invalid")

    def test_capture_directory_reached_through_a_junction_rejected(self):
        if os.name != "nt":
            self.skipTest("junctions are Windows-only")
        import _winapi
        self.write_summary()
        self.write_trace()
        self.assertEqual(self.capture_fixture()["state"], "complete")
        links = tempfile.TemporaryDirectory()
        self.addCleanup(links.cleanup)
        link = Path(links.name).resolve() / "link"
        _winapi.CreateJunction(str(self.directory), str(link))
        self.addCleanup(os.rmdir, link)
        for metadata_only in (False, True):
            with self.subTest(metadata_only=metadata_only):
                result = performance_capture.inspect_capture(link, "frames", (3, 2), "PPSA00001", "01.000.000", metadata_only)
                self.assertEqual(result["state"], "invalid")
                self.assertIn("reparse points", result["reason"])


class LossEvidence(CaptureFixture):
    def test_loss_distinctions(self):
        for lost, totals in ((3, False), (0, True), (3, True), (0, False)):
            with self.subTest(lost=lost, totals=totals):
                summary = copy.deepcopy(self.summary)
                trace = copy.deepcopy(self.trace)
                summary["trace_dropped"] = True
                if lost or totals:
                    summary["trace_dropped_threads"] = {"presenter": {"events_lost": lost, "totals_full": totals}}
                if lost:
                    trace["traceEvents"].append({"name": "trace buffer full", "ph": "i", "ts": 10000.0,
                                                 "pid": 42, "tid": 1, "args": {"events_lost": lost}})
                self.write_summary(summary)
                self.write_trace(trace)
                result = self.capture_fixture()
                self.assertEqual(result["state"], "complete", result)
                expected = {"events": "incomplete" if lost else "complete", "totals": "incomplete" if totals else "complete"}
                if not lost and not totals:
                    expected = {"events": "unknown", "totals": "unknown"}
                self.assertEqual(result["completeness"], expected)
                self.assertTrue(result["warnings"])

    def test_unbound_counts_do_not_imply_event_or_total_loss(self):
        self.write_trace()
        for draw, storage in ((7, 0), (0, 3), (7, 3), (0, 0)):
            for totals in (False, True):
                with self.subTest(draw=draw, storage=storage, totals=totals):
                    summary = dict(self.summary, trace_dropped=bool(draw or storage or totals),
                                   owned_draw_counts={"OwnedDraw.unbound": draw},
                                   owned_storage_counts={"OwnedStorage.unbound": storage})
                    if totals:
                        summary["trace_dropped_threads"] = {"presenter": {"totals_full": True}}
                    self.write_summary(summary)
                    result = self.capture_fixture()
                    self.assertEqual(result["state"], "complete", result)
                    expected = {"events": "complete", "totals": "incomplete" if totals else "complete"}
                    self.assertEqual(result["completeness"], expected)
                    self.assertEqual("7 unbound draw counts could not be attributed." in result["warnings"], bool(draw))
                    self.assertEqual("3 unbound storage counts could not be attributed." in result["warnings"], bool(storage))
                    self.assertEqual(len(result["warnings"]), bool(draw) + bool(storage) + totals)

    def test_invalid_unbound_counts(self):
        self.write_trace()
        for field, key in (("owned_draw_counts", "OwnedDraw.unbound"), ("owned_storage_counts", "OwnedStorage.unbound")):
            for counts, dropped in (({key: 7}, False), ({key: True}, True), ({key: -1}, True), ({key: "7"}, True), ([], True)):
                with self.subTest(field=field, counts=counts, dropped=dropped):
                    self.write_summary(dict(self.summary, trace_dropped=dropped, **{field: counts}))
                    for metadata_only in (False, True):
                        self.assertEqual(self.capture_fixture(metadata_only=metadata_only)["state"], "invalid")

    def test_gpu_loss_without_first_loss_marker(self):
        self.summary["trace_dropped"] = True
        self.summary["trace_dropped_threads"] = {
            "gpu": {"events_lost": 1, "totals_full": False},
            "presenter": {"events_lost": 2, "totals_full": False},
        }
        gpu_track = {"name": "thread_name", "ph": "M", "ts": 0, "pid": 42, "tid": 2,
                     "args": {"name": "gpu"}}
        presenter_marker = {"name": "trace buffer full", "ph": "i", "ts": 10000,
                            "pid": 42, "tid": 1, "args": {"events_lost": 2}}
        self.trace["traceEvents"].extend((gpu_track, presenter_marker))
        self.write_summary()
        self.write_trace()
        result = self.capture_fixture()
        self.assertEqual(result["state"], "complete", result)
        self.assertEqual(result["completeness"], {"events": "incomplete", "totals": "complete"})
        self.assertTrue(result["warnings"])

        for count, expected in ((performance_capture.UINT64_MAX, "complete"),
                                (performance_capture.UINT64_MAX + 1, "invalid")):
            with self.subTest(summary_gpu_loss_count=count):
                self.summary["trace_dropped_threads"]["gpu"]["events_lost"] = count
                self.write_summary()
                self.assertEqual(self.capture_fixture()["state"], expected)
        self.summary["trace_dropped_threads"]["gpu"]["events_lost"] = 1
        self.write_summary()

        presenter_marker["args"]["events_lost"] = 3
        self.write_trace()
        self.assertEqual(self.capture_fixture()["state"], "invalid")
        presenter_marker["args"]["events_lost"] = 2

        self.trace["traceEvents"].remove(gpu_track)
        self.write_trace()
        self.assertEqual(self.capture_fixture()["state"], "invalid")
        self.trace["traceEvents"].append(gpu_track)

        self.summary["trace_dropped_threads"]["gpu"]["events_full_after_s"] = 0.01
        self.write_summary()
        self.write_trace()
        self.assertEqual(self.capture_fixture()["state"], "invalid")
        del self.summary["trace_dropped_threads"]["gpu"]["events_full_after_s"]
        self.write_summary()

        gpu_marker = {**presenter_marker, "tid": 2}
        self.trace["traceEvents"].append(gpu_marker)
        for count, expected in ((0, "invalid"), (2, "invalid"), (1, "complete")):
            with self.subTest(gpu_marker_count=count):
                gpu_marker["args"] = {"events_lost": count}
                self.write_trace()
                self.assertEqual(self.capture_fixture()["state"], expected)

    def test_loss_counts_agree_for_threads_with_the_same_name(self):
        self.trace["traceEvents"].append({"name": "thread_name", "ph": "M", "ts": 0, "pid": 42, "tid": 2,
                                          "args": {"name": "presenter"}})
        for tid, lost in ((1, 2), (2, 3)):
            self.trace["traceEvents"].append({"name": "trace buffer full", "ph": "i", "ts": 10000,
                                              "pid": 42, "tid": tid, "args": {"events_lost": lost}})
        self.write_trace(self.trace)
        self.summary["trace_dropped"] = True
        for name, count, expected in (("presenter", 5, "complete"), ("presenter", 2, "invalid"),
                                      ("worker", 5, "invalid"), ("presenter", 0, "invalid")):
            with self.subTest(name=name, count=count):
                self.summary["trace_dropped_threads"] = {name: {"events_lost": count, "totals_full": False}}
                self.write_summary(self.summary)
                self.assertEqual(self.capture_fixture()["state"], expected)


class AbScheduleWarnings(unittest.TestCase):
    def test_active_ab_schedule_from_recipe_or_host_is_warned_and_kept(self):
        base = {"APS5_AB": "5:APS5_NO_TARGET_MEMO"}
        environment, removed = performance_capture.clean_environment(base, {}, ".", "seconds", (30, 10))
        self.assertEqual(environment["APS5_AB"], "5:APS5_NO_TARGET_MEMO")
        self.assertNotIn("APS5_AB", removed)
        warnings = performance_capture.ab_schedule_warnings(environment)
        self.assertEqual(len(warnings), 1)
        self.assertIn("APS5_AB=5:APS5_NO_TARGET_MEMO", warnings[0])
        recipe_set, _ = performance_capture.clean_environment({}, {"APS5_AB": "2:X"}, ".", "seconds", (30, 10))
        self.assertEqual(len(performance_capture.ab_schedule_warnings(recipe_set)), 1)

    def test_clean_profile_without_ab_or_with_disabled_ab_has_no_warning(self):
        self.assertEqual(performance_capture.ab_schedule_warnings({"APS5_TRACE_SECONDS": "30:10"}), [])
        self.assertEqual(performance_capture.ab_schedule_warnings({"APS5_AB": "0"}), [])
        self.assertEqual(performance_capture.ab_schedule_warnings({"APS5_AB": " "}), [])


if __name__ == "__main__":
    unittest.main()
