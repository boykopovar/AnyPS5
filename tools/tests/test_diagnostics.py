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

from test_trace_digest import EVENTS, SUMMARY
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

    def test_partial_corrupt_capture(self):
        broken = self.folder / "bad.json.gz"
        broken.write_bytes(gzip.compress(b"[]")[:10] + b"\x07" * 12)
        report = self.cli("analyze", self.folder, code=7)
        self.assertEqual(report["artifacts"][0]["artifact"], self.trace.name)
        self.assertEqual(report["errors"][0]["artifact"], broken.name)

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

        def trace_item(*rows):
            path.write_text("".join(json.dumps(row) + "\n" for row in rows), encoding="utf8")
            return next(item for item in self.cli("analyze", self.folder)["artifacts"] if item["kind"] == "trace")

        self.assertEqual(trace_item(SUMMARY)["performance"]["frames"], 3)
        exact = dict(SUMMARY, trace=plain.name, commit="exact")
        self.assertEqual(trace_item(exact, SUMMARY)["metadata"]["summary"], exact)
        self.assertIsNone(trace_item(exact, exact, SUMMARY)["metadata"]["summary"])
        self.assertIsNone(trace_item(SUMMARY, SUMMARY)["metadata"]["summary"])
        self.trace.write_bytes(gzip.compress(plain.read_bytes()))
        path.write_text(json.dumps(SUMMARY), encoding="utf8")
        traces = {item["artifact"]: item for item in self.cli("analyze", self.folder)["artifacts"] if item["kind"] == "trace"}
        self.assertIsNone(traces[plain.name]["metadata"]["summary"])
        self.assertEqual(traces[self.trace.name]["metadata"]["summary"], SUMMARY)
        plain.unlink()
        self.assertEqual(trace_item(exact)["performance"]["frames"], 3)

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

    def test_incomplete(self):
        marker = {"name": "trace buffer full", "ph": "i", "ts": 1500, "tid": 1, "args": {"events_lost": 8}}
        self.trace.write_bytes(gzip.compress(json.dumps(EVENTS + [marker]).encode()))
        self.assertEqual(self.cli("analyze", self.trace, code=7)["artifacts"][0]["quality"]["events_lost"], 8)
        self.trace.write_bytes(gzip.compress(json.dumps(EVENTS + [EVENTS[-2]]).encode()))
        self.cli("analyze", self.trace, code=7)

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
                             ({"comparability": "custom", "new": ["audio/alice.wav"]}, {"comparability": "custom", "new": ["audio[redacted]"]})):
            self.assertEqual(engine.sanitize({"additional": value}), {"additional": clean})

    def test_sanitize_splits_the_category_of_comparison_findings_only_once(self):
        def compared(finding):
            return engine.sanitize({"kind": "report", "baseline": "a", "candidate": "b", "comparability": "unverified", "metrics": {},
                                    "new": [finding], "no_longer_observed": []})["new"][0]
        for value in ("missing/?!sceUserServiceGetEvent", "loss/Dropped events"):
            self.assertEqual(compared(value), value)
        for value in ("missing//home/private/file", "stop/password=private", "audio//Users/private", "stop/C:\\Users\\private"):
            self.assertRegex(compared(value), r"^(?:missing|stop|audio)/\[redacted\]$")
        self.assertEqual(compared("stop/" * 5000 + "crash"), "stop/stop[redacted]")
        self.assertEqual(compared("stop/" + "a" * 1000000), "stop/" + "a" * 1000000)
        self.assertEqual(engine.sanitize("written by alice.b+c@example.com today"), "written by [redacted]")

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

    def test_timeline(self):
        output = self.folder / "page.html"
        self.assertGreater(self.cli("timeline", self.trace, "--output", output)["bars"], 0)
        self.assertIn("<svg", output.read_text(encoding="utf8"))
        self.cli("timeline", self.trace, "--output", output, code=3)

    def test_memory(self):
        log = self.folder / "memory.log"
        log.write_text("[memory] map anon 0x100+0x20\n[memory] unmap 0x200+0x30\n")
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

    def test_audio_graph(self):
        log = self.folder / "audio.log"
        log.write_text("[audioout] port 1: device 3 did not drain in 200 ms\n" * 2)
        self.assertEqual(self.cli("analyze", log)["findings"][0]["evidence"]["lines"], 2)
        graph = self.folder / "graph.json"
        graph.write_text(json.dumps(dict(version=1, total_calls=0, dropped_callsite_events=0, edges=[])))
        self.assertEqual(self.cli("analyze", graph)["artifacts"][0]["kind"], "graph")

    def test_timeout_cancel(self):
        for name, flags in (("cancel", ["--cancel-file", self.trace]), ("timeout", ["--timeout", "0.3"])):
            out = self.folder / name
            self.cli("capture", "--exe", sys.executable, "--arg=-c", "--arg=import time,pathlib;time.sleep(1);"
                     "pathlib.Path('orphan').touch()", "--cwd", self.folder, "--output", out, *flags, code=6)
        time.sleep(1.2)
        self.assertFalse((self.folder / "orphan").exists())

    @unittest.skipUnless(os.environ.get("DIAGNOSTICS_GUI_TEST"), "requires a desktop")
    def test_gui(self):
        import diagnostics_gui
        root = diagnostics_gui.tk.Tk()
        root.withdraw()
        self.addCleanup(root.destroy)
        window = diagnostics_gui.Window(root)
        root.clipboard_clear = mock.Mock()
        root.clipboard_append = mock.Mock()
        for action in ("startup", "analyze", "summary"):
            window.path.set(str(self.trace))
            if action != "startup":
                getattr(window, action)()
            deadline = time.monotonic() + 60
            while window.child and time.monotonic() < deadline:
                root.update()
                time.sleep(.02)
            self.assertIsNone(window.child)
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
        window.report["omitted"] = {"/findings": 5}
        with mock.patch.object(window, "start") as start:
            window.summary()
            start.assert_called_once_with("summary", str(self.trace))


if __name__ == "__main__":
    unittest.main()
