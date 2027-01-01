import gzip
import argparse
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch
from xml.etree import ElementTree

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import trace_digest
import trace_timeline


def complete(tid, name, ts, dur):
    return {"name": name, "ph": "X", "ts": ts, "dur": dur, "pid": 7, "tid": tid}


def document(items):
    names = [
        {"name": "thread_name", "ph": "M", "ts": 0, "pid": 7, "tid": 1, "args": {"name": "queue worker"}},
        {"name": "thread_name", "ph": "M", "ts": 0, "pid": 7, "tid": 2, "args": {"name": "presenter"}},
    ]
    return {"traceEvents": names + items}


def trace_of(items):
    return trace_digest.Trace(document(items))


class TimelineTests(unittest.TestCase):
    def test_cli_default_window_includes_the_recorded_capture_end(self):
        path = Path(self.tmp.name) / "capture.json"
        end = {"name": "present window end", "ph": "i", "ts": 16000, "pid": 7, "tid": 2, "s": "g"}
        path.write_text(json.dumps(document(self.items + [end])), encoding="utf-8")

        self.assertEqual(trace_timeline.main([str(path)]), 0)
        self.assertIn("window 0.000 to 16.000 ms", path.with_suffix(".html").read_text(encoding="utf-8"))

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.items = [
            complete(1, "Driver.Packet", 0, 4000),
            complete(1, "Driver.Packet", 5000, 2000),
            complete(2, "Driver.Present", 3000, 6000),
        ]

    def test_window_clips_slices_to_the_range(self):
        slices = trace_timeline.window_slices(trace_of(self.items), 2000, 6000)
        durations = sorted(slice_["dur"] for slice_ in slices)
        self.assertEqual(durations, [1000, 2000, 3000])

    def test_fractional_slice_ends_on_the_window_boundary(self):
        trace = trace_of([complete(1, "outer", 10000.1, 20000.2),
                          complete(1, "nested", 30000.299, 0.001),
                          complete(1, "next", 30000.3, 1)])
        before = trace_timeline.window_slices(trace, 0, 30000.3)
        self.assertEqual([(s["name"], s["clipped"]) for s in before], [("outer", None), ("nested", None)])
        after = trace_timeline.window_slices(trace, 30000.3, 30001.3)
        self.assertEqual([s["name"] for s in after], ["next"])

    def test_cli_window_can_start_at_the_last_fractional_slice_end(self):
        path = Path(self.tmp.name) / "capture.json"
        path.write_text(json.dumps(document([complete(1, "last", 20000.1, 1.1)])), encoding="utf-8")
        self.assertEqual(trace_timeline.main([str(path), "--from-ms", "20.0012"]), 0)
        self.assertIn("0 threads, 0 bars", path.with_suffix(".html").read_text(encoding="utf-8"))

    def test_cli_shows_nanosecond_times_in_the_window_and_tooltips(self):
        path = Path(self.tmp.name) / "capture.json"
        capture = document([
            complete(1, "outer", 1000.1, 0.301),
            complete(1, "inner", 1000.253, 0.001),
            {"name": "present", "ph": "i", "ts": 1000.2, "tid": 2, "args": {"present": 6}},
            {"name": "present", "ph": "i", "ts": 1000.3, "tid": 2, "args": {"present": 7}},
            {"name": "trace buffer full", "ph": "i", "ts": 1000.401, "tid": 1, "args": {"events_lost": 5}},
        ])
        path.write_text(json.dumps(capture), encoding="utf-8")
        self.assertEqual(trace_timeline.main([str(path), "--from-ms", "1.0002", "--to-ms", "1.0003"]), 0)
        page = path.with_suffix(".html").read_text(encoding="utf-8")
        self.assertIn("window 1.0002 to 1.0003 ms", page)
        self.assertIn("outer (0.0001 ms visible of 0.000301 ms, clipped at both edges)", page)
        self.assertIn("inner (0.000001 ms)", page)
        self.assertIn("Present 6 at 1.0002 ms", page)
        self.assertIn("Present 7 at 1.0003 ms", page)
        self.assertIn("buffer full at 1.000401 ms", page)

    def test_cli_fractional_window_preserves_exact_boundaries(self):
        path = Path(self.tmp.name) / "capture.json"
        events = [complete(1, "before", 951, 50), complete(1, "after", 2007, 50)]
        times = (1000.999, 1001, 1001.001, 2006.999, 2007, 2007.001)
        events.extend({"name": "present", "ph": "i", "ts": ts, "tid": 2, "args": {"present": number}}
                      for number, ts in enumerate(times))
        path.write_text(json.dumps(document(events)), encoding="utf-8")

        for start, end, bars, markers in (
            ("1.001", "2.007", 0, (1, 2, 3, 4)),
            ("1.00100000000000005684341886080701", "2.007", 0, (1, 2, 3, 4)),
            ("1.001", "2.00700000000000011368683772161503", 0, (1, 2, 3, 4)),
            ("1.0009999999999", "1.001", 1, (1,)),
            ("1.000999", "1.001", 1, (0, 1)),
            ("2.007", "2.007001", 1, (4, 5)),
        ):
            with self.subTest(start=start, end=end):
                self.assertEqual(trace_timeline.main([str(path), "--from-ms", start, "--to-ms", end]), 0)
                page = path.with_suffix(".html").read_text(encoding="utf-8")
                self.assertIn(f", {bars} bars", page)
                root = ElementTree.fromstring(page[page.index("<svg"):page.index("</svg>") + len("</svg>")])
                titles = [label for title in root.findall("{*}line/{*}title") for label in title.text.splitlines()]
                self.assertEqual([label.split(" at ")[0] for label in titles], [f"Present {n}" for n in markers])

    def test_coincident_present_markers_share_a_tooltip(self):
        laid = trace_timeline.layout([], 100, 100, 800, presents=[(99, 4), (100, 5), (100, None), (101, 6)])
        root = ElementTree.fromstring(trace_timeline.svg(laid))
        self.assertEqual([title.text for title in root.findall("{*}line/{*}title")],
                         ["Present 5 at 0.100 ms\nPresent at 0.100 ms"])

    def test_coincident_nested_bars_share_a_tooltip_only_on_the_same_row(self):
        items = [complete(1, "outer", 0, 10000), complete(1, "first", 9998, 1),
                 complete(1, "second", 9999, 1), complete(2, "other", 9999, 1)]
        laid = trace_timeline.layout(trace_timeline_slices(items), 0, 10000, 100)
        root = ElementTree.fromstring(trace_timeline.svg(laid))
        self.assertEqual([title.text for title in root.findall("{*}rect/{*}title")],
                         ["outer (10.000 ms), tid 1", "first (0.001 ms), tid 1\nsecond (0.001 ms), tid 1",
                          "other (0.001 ms), tid 2"])

    def test_cli_ranks_clipped_durations_before_applying_the_slice_cap(self):
        path = Path(self.tmp.name) / "capture.json"
        capture = document([
            complete(1, "ends at start", 0, 10000),
            complete(1, "crosses start", 0, 11000),
            complete(2, "inside", 12000, 4000),
            complete(1, "crosses end", 18000, 12000),
            complete(2, "starts at end", 20000, 10000),
        ])
        path.write_text(json.dumps(capture), encoding="utf-8")

        status = trace_timeline.main([str(path), "--from-ms", "10", "--to-ms", "20", "--max-slices", "1"])
        self.assertEqual(status, 0)
        page = path.with_suffix(".html").read_text(encoding="utf-8")
        self.assertIn("inside (4.000 ms), tid 2", page)
        self.assertEqual(page.count("<rect "), 1)
        self.assertIn("2 shorter slices left out by --max-slices", page)

    def test_cli_keeps_the_first_equal_visible_duration_at_the_limit(self):
        path = Path(self.tmp.name) / "capture.json"
        for first, second in ((complete(1, "first", 10000.1, 100.3), complete(1, "second", 20000.1, 100.3)),
                              (complete(1, "first", 9999.1, 101.3), complete(1, "second", 20000.1, 101.3))):
            with self.subTest(start=first["ts"]):
                path.write_text(json.dumps(document([first, second])), encoding="utf-8")
                self.assertEqual(trace_timeline.main([str(path), "--from-ms", "10.0001", "--to-ms", "20.1004",
                                                      "--max-slices", "1"]), 0)
                page = path.with_suffix(".html").read_text(encoding="utf-8")
                self.assertIn("<title>first (", page)
                self.assertNotIn("<title>second (", page)
                self.assertIn("1 slice left out by --max-slices. Visible durations tied at the cutoff.", page)

    def test_cli_saves_trace_labels_with_invalid_svg_characters(self):
        path = Path(self.tmp.name) / "capture.json"
        capture = document([complete(1, "driver\u0000\ufffe", 0, 1)])
        capture["traceEvents"][0]["args"]["name"] = "worker\u0001 & queue"
        path.write_text(json.dumps(capture), encoding="utf-8")
        done = subprocess.run([sys.executable, trace_timeline.__file__, str(path)], capture_output=True, timeout=5)
        self.assertEqual(done.returncode, 0, done.stderr)
        page = path.with_suffix(".html").read_text(encoding="utf-8")
        self.assertIn("driver\ufffd\ufffd", page)
        self.assertIn("worker\ufffd &amp; queue", page)

    def test_cli_saves_present_titles_with_invalid_svg_characters(self):
        path = Path(self.tmp.name) / "capture.json"
        event = {"name": "present", "ph": "i", "ts": 5, "tid": 2, "args": {"present": "a\u0000"}}
        path.write_text(json.dumps(document(self.items + [event])), encoding="utf-8")
        done = subprocess.run([sys.executable, trace_timeline.__file__, str(path)], capture_output=True, timeout=5)
        self.assertEqual(done.returncode, 0, done.stderr)
        page = path.with_suffix(".html").read_text(encoding="utf-8")
        self.assertIn("<title>Present a\ufffd at 0.005 ms</title>", page)
        ElementTree.fromstring(page[page.index("<svg"):page.index("</svg>") + len("</svg>")])

    def test_window_keeps_only_the_selected_threads(self):
        slices = trace_timeline.window_slices(trace_of(self.items), 0, 10000, threads=["presenter"])
        self.assertEqual([slice_["name"] for slice_ in slices], ["Driver.Present"])

    def test_cli_thread_filter_preserves_the_default_window_end(self):
        path = Path(self.tmp.name) / "capture.json"
        path.write_text(json.dumps(document(self.items)), encoding="utf-8")
        for start, expected in ((0, "window 0.000 to 9.000 ms, 1 threads, 2 bars"),
                                (8, "window 8.000 to 9.000 ms, 0 threads, 0 bars")):
            with self.subTest(start=start):
                out = path.with_name(f"capture-{start}.html")
                done = subprocess.run([sys.executable, trace_timeline.__file__, str(path), "-o", str(out),
                                       "--thread", "queue worker", "--from-ms", str(start)],
                                      capture_output=True, text=True, timeout=5)
                self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
                page = out.read_text(encoding="utf-8")
                self.assertIn(expected, page)
                self.assertNotIn("Driver.Present", page)
                self.assertIn("No presents recorded in this window.", page)

    def test_cli_keeps_present_markers_with_thread_filter(self):
        path = Path(self.tmp.name) / "capture.json"
        events = [
            {"name": "present", "ph": "i", "ts": ts, "tid": 2, "args": {"present": number}}
            for ts, number in ((1000, 1), (2000, 2), (5000, 3), (9000, 4), (10000, 5))
        ]
        path.write_text(json.dumps(document(self.items + events)), encoding="utf-8")
        done = subprocess.run([sys.executable, trace_timeline.__file__, str(path), "--thread", "queue worker",
                               "--from-ms", "2", "--to-ms", "9", "--max-slices", "1"],
                              capture_output=True, text=True, timeout=5)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        page = path.with_suffix(".html").read_text(encoding="utf-8")
        self.assertIn(">Presents</text>", page)
        self.assertEqual(page.count("<line "), 3)
        self.assertIn('<line x1="120.00" x2="120.00"', page)
        self.assertIn('<line x1="1120.00" x2="1120.00"', page)
        for number, ms in ((2, 2), (3, 5), (4, 9)):
            self.assertIn(f"<title>Present {number} at {ms:.3f} ms</title>", page)
        self.assertNotIn("Driver.Present", page)
        self.assertNotIn("No presents recorded in this window.", page)
        self.assertEqual(page.count("<rect "), 1)

    def test_cli_default_window_includes_events_after_the_last_slice(self):
        trailing_events = [
            {"name": "present", "ph": "i", "ts": 12000, "tid": 2, "args": {"present": 1}},
            {"name": "trace buffer full", "ph": "i", "ts": 13000, "tid": 2, "args": {"events_lost": 8}},
            {"name": "presenter folded", "ph": "C", "ts": 14000, "tid": 2, "args": {"ms": 2}},
        ]
        path = Path(self.tmp.name) / "capture.json"
        out = path.with_suffix(".html")
        for event in trailing_events:
            with self.subTest(event=event["name"]):
                path.write_text(json.dumps(document(self.items + [event])), encoding="utf-8")
                done = subprocess.run([sys.executable, trace_timeline.__file__, str(path), "-o", str(out),
                                       "--thread", "queue worker", "--from-ms", "10"],
                                      capture_output=True, text=True, timeout=5)
                self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
                window_end_ms = event["ts"] / 1000
                self.assertIn(f"window 10.000 to {window_end_ms:.3f} ms, 0 threads, 0 bars", out.read_text(encoding="utf-8"))

    def test_cli_reports_event_loss_in_plain_and_compressed_captures(self):
        capture = document(self.items + [
            {"name": "thread_name", "ph": "M", "tid": 3, "args": {"name": "<worker&>"}},
            {"name": "trace buffer full", "ph": "i", "ts": 1500, "tid": 1, "args": {"events_lost": 8}},
            {"name": "trace buffer full", "ph": "i", "ts": 8000, "tid": 3, "args": {"events_lost": 3}},
        ])
        for compressed in (False, True):
            with self.subTest(compressed=compressed):
                path = Path(self.tmp.name) / ("capture.json.gz" if compressed else "capture.json")
                opener = gzip.open if compressed else open
                with opener(path, "wt", encoding="utf-8") as handle:
                    json.dump(capture, handle)
                before = path.read_bytes()
                out = Path(self.tmp.name) / "capture.html"
                done = subprocess.run([sys.executable, trace_timeline.__file__, str(path), "-o", str(out), "--max-slices", "1"],
                                      capture_output=True, text=True, timeout=5)
                self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
                text = out.read_text(encoding="utf-8")
                self.assertIn("Incomplete trace: 11 events lost", text)
                self.assertIn("Gaps may contain unrecorded work", text)
                self.assertIn("queue worker (tid 1): buffer full at 1.500 ms; 8 events lost across the capture", text)
                self.assertIn("&lt;worker&amp;&gt; (tid 3): buffer full at 8.000 ms; 3 events lost across the capture", text)
                self.assertNotIn("<worker&>", text)
                self.assertIn("2 shorter slices left out by --max-slices", text)
                self.assertEqual(path.read_bytes(), before)

    def test_cli_loss_warning_respects_threads_and_covers_the_capture(self):
        for lost, thread, bounds, expected in ((8, "queue worker", [], True), (8, "presenter", [], False),
                                                (0, None, [], False), (8, None, ["--from-ms", "2", "--to-ms", "6"], True)):
            with self.subTest(lost=lost, thread=thread, bounds=bounds):
                path = Path(self.tmp.name) / "capture.json"
                path.write_text(json.dumps(document(self.items + [
                    {"name": "trace buffer full", "ph": "i", "ts": 1500, "tid": 1, "args": {"events_lost": lost}},
                ])), encoding="utf-8")
                out = Path(self.tmp.name) / "capture.html"
                options = ["--thread", thread] if thread else []
                done = subprocess.run([sys.executable, trace_timeline.__file__, str(path), "-o", str(out), *options, *bounds],
                                      capture_output=True, text=True, timeout=5)
                self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
                text = out.read_text(encoding="utf-8")
                self.assertEqual("Incomplete trace:" in text, expected)
                self.assertEqual("events lost across the capture" in text, expected)

    def test_cli_reports_loss_on_a_thread_without_retained_slices(self):
        path = Path(self.tmp.name) / "capture.json"
        path.write_text(json.dumps([
            {"name": "trace buffer full", "ph": "i", "ts": 1500, "tid": 9, "args": {"events_lost": 8}},
        ]), encoding="utf-8")
        out = Path(self.tmp.name) / "capture.html"
        done = subprocess.run([sys.executable, trace_timeline.__file__, str(path), "-o", str(out), "--thread", "tid 9"],
                              capture_output=True, text=True, timeout=5)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        text = out.read_text(encoding="utf-8")
        self.assertIn("Incomplete trace: 8 events lost", text)
        self.assertIn("tid 9: buffer full at 1.500 ms; 8 events lost across the capture", text)
        self.assertIn("window 0.000 to 1.500 ms, 0 threads, 0 bars", text)

    def test_layout_places_bars_and_gives_tiny_slices_a_pixel(self):
        items = [complete(1, "Driver.Packet", 0, 5000), complete(1, "Tiny", 6000, 1)]
        laid = trace_timeline.layout(trace_timeline_slices(items), 0, 10000, 1000)
        first = next(bar for bar in laid["bars"] if bar["name"] == "Driver.Packet")
        tiny = next(bar for bar in laid["bars"] if bar["name"] == "Tiny")
        self.assertAlmostEqual(first["x"], trace_timeline.LABEL_WIDTH)
        self.assertAlmostEqual(first["w"], 500.0)
        self.assertEqual(tiny["w"], 1.0)

    def test_clipped_bars_keep_full_duration_and_name_the_clipped_edges(self):
        items = [complete(1, "Long", 0, 10000), complete(1, "Inner", 4000, 1000), complete(1, "Head", 0, 4000)]
        slices = trace_timeline.window_slices(trace_of(items), 3000, 6000)
        laid = trace_timeline.layout(slices, 3000, 6000, 1000)
        long_bar = next(bar for bar in laid["bars"] if bar["name"] == "Long")
        inner = next(bar for bar in laid["bars"] if bar["name"] == "Inner")
        head = next(bar for bar in laid["bars"] if bar["name"] == "Head")
        self.assertEqual((long_bar["ms"], long_bar["full_ms"], long_bar["clipped"]), (3.0, 10.0, "both"))
        self.assertEqual((head["ms"], head["full_ms"], head["clipped"]), (1.0, 4.0, "left"))
        self.assertEqual((inner["ms"], inner["full_ms"], inner["clipped"]), (1.0, 1.0, None))
        self.assertAlmostEqual(long_bar["w"], 1000.0)
        rendered = trace_timeline.svg(laid)
        self.assertIn("Long (3.000 ms visible of 10.000 ms, clipped at both edges), tid 1", rendered)
        self.assertIn("Head (1.000 ms visible of 4.000 ms, clipped at its left edge), tid 1", rendered)
        self.assertIn("Inner (1.000 ms), tid 1", rendered)

    def test_layout_orders_rows_by_thread_name(self):
        laid = trace_timeline.layout(trace_timeline_slices(self.items), 0, 10000, 1000)
        self.assertEqual(laid["threads"], [("presenter", 0), ("queue worker", trace_timeline.ROW_HEIGHT)])

    def test_long_thread_label_does_not_overlap_bars_or_shorten_the_axis(self):
        name = "queue worker 0x0000000100112233"
        trace = trace_of([{"name": "thread_name", "ph": "M", "tid": 1, "args": {"name": name}},
                          complete(1, "full", 0, 1000)])
        laid = trace_timeline.layout(trace_timeline.window_slices(trace, 0, 1000), 0, 1000, 350,
                                     presents=[(0, 1), (1000, 2)])
        root = ElementTree.fromstring(trace_timeline.svg(laid))
        label = next(text for text in root.findall("{*}text") if text.text == name)
        bar = root.find("{*}rect")
        left = float(bar.get("x"))
        self.assertGreater(left, trace_timeline.LABEL_WIDTH)
        self.assertLess(float(label.get("x")) + float(label.get("textLength")), left)
        self.assertEqual(float(bar.get("width")), 350)
        self.assertEqual(float(root.get("width")), left + 350)
        self.assertEqual([float(line.get("x1")) for line in root.findall("{*}line")], [left, left + 350])

    def test_layout_scales_narrow_windows_and_their_present_markers_to_the_full_axis(self):
        trace = trace_of([complete(1, "tiny interval", 5e-11, 5e-11)])
        slices = trace_timeline.window_slices(trace, 0, 1e-10)
        result = trace_timeline.layout(slices, 0, 1e-10, 1000, presents=[(1e-10, 7)])
        self.assertAlmostEqual(result["bars"][0]["x"], trace_timeline.LABEL_WIDTH + 500)
        self.assertAlmostEqual(result["bars"][0]["w"], 500)
        self.assertEqual(result["presents"][0][0], result["width"])

    def test_layout_aligns_fractional_offsets_with_the_clipped_duration(self):
        start, middle, end = 60000000.123, 60000000.124, 60000000.126
        trace = trace_of([complete(1, "outer", 60000000, 1), complete(1, "inner", middle, 0.001)])
        slices = trace_timeline.window_slices(trace, start, end)
        laid = trace_timeline.layout(slices, start, end, 900, presents=[(middle, 8)])
        outer, inner = laid["bars"]
        self.assertEqual(outer["w"], 900)
        self.assertEqual(inner["w"], 300)
        self.assertEqual(inner["x"], outer["x"] + 300)
        self.assertEqual(laid["presents"][0][0], inner["x"])

    def test_bar_stays_in_narrow_window(self):
        for begin, end, offset in [(1000, 1000.0000000000001, 0), (1000.0000000000001, 1000.0000000000002, 500)]:
            with self.subTest(begin=begin):
                trace = trace_of([complete(1, "brief", begin, 1.4e-13)])
                slices = trace_timeline.window_slices(trace, 1000, end)
                bar = trace_timeline.layout(slices, 1000, end, 1000)["bars"][0]
                self.assertEqual(bar["x"], trace_timeline.LABEL_WIDTH + offset)
                self.assertEqual(bar["w"], 1000 - offset)
                self.assertEqual(bar["ms"], 1.4e-16)

    def test_last_subpixel_slice_keeps_its_visible_width_inside_the_plot(self):
        slices = trace_timeline_slices([complete(1, "last", 9999, 1)])
        result = trace_timeline.layout(slices, 0, 10000, 100)
        bar = result["bars"][0]
        self.assertEqual(bar["w"], 1.0)
        self.assertEqual(bar["x"] + bar["w"], result["width"])

    def test_capped_layout_keeps_threads_without_winning_bars(self):
        items = [complete(1, "long", 0, 9000), complete(2, "short", 1000, 500)]
        slices = trace_timeline.iter_window_slices(trace_of(items), 0, 10000)
        laid = trace_timeline.layout(slices, 0, 10000, 600, max_slices=1, presents=[(0, 7)])
        self.assertEqual([bar["name"] for bar in laid["bars"]], ["long"])
        self.assertEqual(laid["left_out"], 1)
        self.assertEqual(len(laid["threads"]), 2)
        height = trace_timeline.ROW_HEIGHT
        self.assertEqual([y for _, y in laid["threads"]], [height, 2 * height])
        self.assertEqual(laid["height"], 3 * height)


    def test_layout_places_nested_slices_on_separate_rows(self):
        items = [
            complete(1, "Dispatch", 0, 10000),
            complete(1, "WaitForPipeline", 2000, 5000),
            complete(1, "RecordCompute", 7000, 2000),
        ]
        slices = trace_timeline.window_slices(trace_of(items), 3000, 9000)
        laid = trace_timeline.layout(slices, 3000, 9000, 600)
        bars = {bar["name"]: bar for bar in laid["bars"]}
        self.assertEqual(bars["Dispatch"]["x"], bars["WaitForPipeline"]["x"])
        self.assertEqual(bars["Dispatch"]["y"], 0)
        self.assertEqual(bars["WaitForPipeline"]["y"], trace_timeline.ROW_HEIGHT)
        self.assertEqual(bars["RecordCompute"]["y"], trace_timeline.ROW_HEIGHT)
        self.assertEqual(laid["height"], 2 * trace_timeline.ROW_HEIGHT)
        capped = trace_timeline.layout(slices, 3000, 9000, 600, max_slices=1)
        self.assertEqual(capped["height"], trace_timeline.ROW_HEIGHT)

    def test_threads_that_share_a_name_get_their_own_rows(self):
        names = [{"name": "thread_name", "ph": "M", "ts": 0, "pid": 7, "tid": tid, "args": {"name": "shader prepare"}} for tid in (1, 2)]
        items = names + [complete(tid, "Shader.Prepare", 0, 8000) for tid in (1, 2)]
        laid = trace_timeline.layout(trace_timeline.window_slices(trace_digest.Trace(items), 0, 10000), 0, 10000, 1000)
        self.assertEqual(laid["threads"], [("shader prepare (tid 1)", 0), ("shader prepare (tid 2)", trace_timeline.ROW_HEIGHT)])
        self.assertEqual(sorted((bar["tid"], bar["y"]) for bar in laid["bars"]),
                         [(1, 0), (2, trace_timeline.ROW_HEIGHT)])
        path = Path(self.tmp.name) / "a.json"
        path.write_text(json.dumps(items), encoding="utf-8")
        out = Path(self.tmp.name) / "a.html"
        done = subprocess.run([sys.executable, str(Path(trace_timeline.__file__)), str(path), "-o", str(out), "--thread", "shader prepare"],
                              capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)
        text = out.read_text(encoding="utf-8")
        self.assertIn("2 threads, 2 bars", text)
        for tid in (1, 2):
            self.assertIn(f">shader prepare (tid {tid})</text>", text)
            self.assertIn(f"<title>Shader.Prepare (8.000 ms), tid {tid}</title>", text)

    def test_capped_tracks_with_the_same_name_keep_their_thread_ids(self):
        items = [{"name": "thread_name", "ph": "M", "tid": tid, "args": {"name": "shader prepare"}}
                 for tid in (3, 7, 19)]
        items.extend(complete(tid, "prepare", 0, dur) for tid, dur in ((3, 10), (7, 2), (19, 1)))
        laid = trace_timeline.layout(trace_timeline_slices(items), 0, 10, 300, max_slices=1)
        self.assertEqual([bar["tid"] for bar in laid["bars"]], [3])
        root = ElementTree.fromstring(trace_timeline.svg(laid))
        self.assertEqual([text.text for text in root.findall("{*}text")],
                         ["shader prepare (tid 3)", "shader prepare (tid 7)", "shader prepare (tid 19)"])

    def test_generated_track_labels_preserve_literal_names(self):
        names = {7: "Pool 1", 12: "Pool 1", 42: "Pool 1 (tid 7)", 43: "Pool 1 (tid 7) #2"}
        items = [{"name": "thread_name", "ph": "M", "tid": tid, "args": {"name": name}}
                 for tid, name in names.items()]
        items.extend(complete(tid, "work", 0, 10 if tid == 12 else 5) for tid in names)
        for cap in (1, 4):
            with self.subTest(cap=cap):
                laid = trace_timeline.layout(trace_timeline_slices(items), 0, 10, 300, max_slices=cap)
                root = ElementTree.fromstring(trace_timeline.svg(laid))
                labels = [text.text for text in root.findall("{*}text")]
                self.assertEqual(len(set(labels)), len(names))
                self.assertIn("tid 7", labels[0])
                self.assertEqual(labels[1:], ["Pool 1 (tid 12)", names[42], names[43]])

    def test_layout_keeps_the_longest_slices_and_counts_the_rest(self):
        laid = trace_timeline.layout(trace_timeline_slices(self.items), 0, 10000, 1000, max_slices=1)
        self.assertEqual(len(laid["bars"]), 1)
        self.assertEqual(laid["bars"][0]["ms"], 6.0)
        self.assertEqual(laid["left_out"], 2)

    def test_layout_preserves_tied_slice_order_at_the_limit(self):
        items = [complete(1, f"slice {index}", index * 100, duration)
                 for index, duration in enumerate((2000, 5000, 3000, 5000, 3000, 5000))]
        slices = trace_timeline_slices(items)
        for limit in (0, 1, 2, 3, 4, 6, 8):
            with self.subTest(limit=limit):
                laid = trace_timeline.layout(iter(slices), 0, 10000, 1000, max_slices=limit)
                expected = sorted(slices, key=lambda entry: -entry["dur"])[:limit]
                self.assertEqual([bar["name"] for bar in laid["bars"]], [entry["name"] for entry in expected])
                self.assertEqual(laid["left_out"], len(slices) - len(expected))

    def test_svg_escapes_slice_names(self):
        laid = trace_timeline.layout(trace_timeline_slices([complete(1, "<script>", 0, 1000)]), 0, 2000, 1000)
        text = trace_timeline.svg(laid)
        self.assertIn("&lt;script&gt;", text)
        self.assertNotIn("<script>", text)

    def test_the_cli_writes_html_and_rejects_a_missing_file(self):
        path = Path(self.tmp.name) / "a.json.gz"
        with gzip.open(path, "wt", encoding="utf-8") as handle:
            json.dump(document(self.items), handle)
        out = Path(self.tmp.name) / "a.html"
        tool = Path(trace_timeline.__file__)
        done = subprocess.run([sys.executable, str(tool), str(path), "-o", str(out)], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn("<svg", out.read_text(encoding="utf-8"))
        missing = subprocess.run([sys.executable, str(tool), str(Path(self.tmp.name) / "none.json.gz")], capture_output=True, text=True)
        self.assertEqual(missing.returncode, 2)
        self.assertIn("FAIL", missing.stderr)

    def test_the_cli_accepts_only_finite_nonnegative_window_bounds(self):
        path = Path(self.tmp.name) / "a.json.gz"
        with gzip.open(path, "wt", encoding="utf-8") as handle:
            json.dump(document(self.items), handle)
        out = Path(self.tmp.name) / "a.html"
        tool = Path(trace_timeline.__file__)
        done = subprocess.run([sys.executable, str(tool), str(path), "-o", str(out), "--from-ms=1", "--to-ms=6.5"],
                              capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn("window 1.000 to 6.500 ms", out.read_text(encoding="utf-8"))
        for option in ("--from-ms", "--to-ms"):
            for value in ("-1", "nan", "inf", "-inf", "1e308"):
                with self.subTest(option=option, value=value):
                    out.unlink(missing_ok=True)
                    done = subprocess.run([sys.executable, str(tool), str(path), "-o", str(out), option + "=" + value],
                                          capture_output=True, text=True)
                    self.assertEqual(done.returncode, 2, done.stderr)
                    self.assertIn(option, done.stderr)
                    self.assertFalse(out.exists())

    def test_the_cli_rejects_a_window_ending_before_it_starts(self):
        path = Path(self.tmp.name) / "capture.json"
        path.write_text(json.dumps(document(self.items)), encoding="utf-8")
        tool = Path(trace_timeline.__file__)
        for label, bounds in (
            ("explicit", ("--from-ms=6", "--to-ms=2")),
            ("default", ("--from-ms=10",)),
        ):
            with self.subTest(label=label):
                out = path.with_name(f"{label}.html")
                done = subprocess.run([sys.executable, str(tool), str(path), "-o", str(out), *bounds],
                                      capture_output=True, text=True)
                self.assertEqual(done.returncode, 2, done.stdout + done.stderr)
                self.assertIn("window end must be at or after its start", done.stderr)
                self.assertFalse(out.exists())

        out = path.with_name("equal.html")
        done = subprocess.run([sys.executable, str(tool), str(path), "-o", str(out), "--from-ms=9", "--to-ms=9"],
                              capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn("window 9.000 to 9.000 ms", out.read_text(encoding="utf-8"))

    def test_the_cli_rejects_sizes_that_are_not_positive(self):
        path = Path(self.tmp.name) / "a.json.gz"
        with gzip.open(path, "wt", encoding="utf-8") as handle:
            json.dump(document(self.items), handle)
        out = Path(self.tmp.name) / "a.html"
        tool = Path(trace_timeline.__file__)
        for option, value in (("--max-slices", "-1"), ("--max-slices", "0"), ("--width", "-500"), ("--width", "0"), ("--width", "x")):
            with self.subTest(option=option, value=value):
                out.unlink(missing_ok=True)
                done = subprocess.run([sys.executable, str(tool), str(path), "-o", str(out), option + "=" + value],
                                      capture_output=True, text=True)
                self.assertEqual(done.returncode, 2, done.stderr)
                self.assertIn(option, done.stderr)
                self.assertFalse(out.exists())

    def test_the_cli_rejects_a_width_that_overflows_layout(self):
        path = Path(self.tmp.name) / "capture.json"
        path.write_text(json.dumps(document(self.items)), encoding="utf-8")
        out = path.with_suffix(".html")
        done = subprocess.run([sys.executable, trace_timeline.__file__, str(path), "--width", str(10**309)],
                              capture_output=True, text=True, timeout=15)
        self.assertEqual(done.returncode, 2, done.stderr)
        self.assertIn("--width", done.stderr)
        self.assertNotIn("Traceback", done.stderr)
        self.assertFalse(out.exists())

    def test_the_cli_reports_a_non_ascii_output_path_as_utf8(self):
        directory = Path(self.tmp.name) / "界"
        directory.mkdir()
        path = directory / "a.json"
        path.write_text(json.dumps(document(self.items)), encoding="utf-8")
        out = directory / "a.html"
        environment = dict(os.environ, PYTHONIOENCODING="cp1252")
        done = subprocess.run([sys.executable, str(Path(trace_timeline.__file__)), str(path), "-o", str(out)],
                              capture_output=True, env=environment)
        self.assertEqual(done.returncode, 0, done.stderr.decode("utf-8", "replace"))
        self.assertEqual(done.stdout.decode("utf-8"), f"wrote {out}\n".replace("\n", os.linesep))
        self.assertIn("<svg", out.read_text(encoding="utf-8"))


    def check_input_alias(self, path, output=None, cwd=None):
        before = path.read_bytes()
        arguments = [sys.executable, str(Path(trace_timeline.__file__)), str(path)]
        if output is not None:
            arguments += ["-o", str(output)]
        done = subprocess.run(arguments, capture_output=True, text=True, cwd=cwd)
        self.assertEqual(done.returncode, 2, done.stdout + done.stderr)
        self.assertIn("output must not overwrite the input trace", done.stderr)
        self.assertNotIn("wrote ", done.stdout)
        self.assertEqual(path.read_bytes(), before)

    def test_cli_preserves_input_with_explicit_or_default_same_output(self):
        for suffix in (".json", ".html"):
            with self.subTest(suffix=suffix):
                path = Path(self.tmp.name) / ("capture" + suffix)
                path.write_text(json.dumps(document(self.items)), encoding="utf-8")
                self.check_input_alias(path, path)
                self.check_input_alias(path, Path(os.path.relpath(path, path.parent)), cwd=path.parent)
                if suffix == ".html":
                    self.check_input_alias(path)

    def test_cli_preserves_compressed_input_with_hardlink_output(self):
        path = Path(self.tmp.name) / "capture.json.gz"
        with gzip.open(path, "wt", encoding="utf-8") as handle:
            json.dump(document(self.items), handle)
        output = Path(self.tmp.name) / "capture.html"
        try:
            os.link(path, output)
        except OSError as error:
            self.skipTest(f"hard links unavailable: {error}")
        self.check_input_alias(path, output)

    def test_cli_preserves_input_with_symlink_alias_in_either_direction(self):
        path = Path(self.tmp.name) / "capture.json"
        path.write_text(json.dumps(document(self.items)), encoding="utf-8")
        alias = Path(self.tmp.name) / "capture.html"
        try:
            alias.symlink_to(path)
        except OSError as error:
            self.skipTest(f"symbolic links unavailable: {error}")
        self.check_input_alias(path, alias)
        self.check_input_alias(alias, path)

    def test_cli_renders_unpaired_surrogates_in_slice_names(self):
        path = Path(self.tmp.name) / "capture.json"
        path.write_text(json.dumps(document([complete(1, "worker \u03b1\ud800", 0, 100)])), encoding="utf-8")
        output = path.with_suffix(".html")
        output.write_text("previous report", encoding="utf-8")
        done = subprocess.run([sys.executable, trace_timeline.__file__, str(path)], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn("worker \u03b1\\ud800", output.read_text(encoding="utf-8"))

    def test_cli_allows_distinct_existing_output_with_identical_contents(self):
        path = Path(self.tmp.name) / "capture.json"
        path.write_text(json.dumps(document(self.items)), encoding="utf-8")
        before = path.read_bytes()
        output = path.with_suffix(".html")
        output.write_bytes(before)
        done = subprocess.run([sys.executable, str(Path(trace_timeline.__file__)), str(path), "-o", str(output)],
                              capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(path.read_bytes(), before)
        self.assertIn("<svg", output.read_text(encoding="utf-8"))


def trace_timeline_slices(items):
    return trace_timeline.window_slices(trace_of(items), 0, 10**12)


class ArgumentValueTests(unittest.TestCase):
    def test_nonnegative_number_accepts_values_from_zero_below_1e300(self):
        self.assertEqual(trace_timeline.nonnegative_number('0.5'), 0.5)
        self.assertEqual(trace_timeline.nonnegative_number('1'), 1.0)
        for value in ('-1', 'abc', '1e300', 'nan', 'inf'):
            with self.subTest(value=value), self.assertRaises(argparse.ArgumentTypeError):
                trace_timeline.nonnegative_number(value)

    def test_positive_integer_accepts_one_and_up(self):
        self.assertEqual(trace_timeline.positive_integer('3'), 3)
        for value in ('0', '-2', 'x', '1.5'):
            with self.subTest(value=value), self.assertRaises(argparse.ArgumentTypeError):
                trace_timeline.positive_integer(value)


class PageTests(unittest.TestCase):
    def test_page_escapes_title_and_notes_and_keeps_the_svg(self):
        text = trace_timeline.page('<svg id="s"></svg>', '<b>T</b>', ['a < b'])
        self.assertIn('<title>&lt;b&gt;T&lt;/b&gt;</title>', text)
        self.assertIn('<li>a &lt; b</li>', text)
        self.assertIn('<svg id="s"></svg></body>', text)


class ClosedPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            path = folder / "capture.json"
            path.write_text(json.dumps(document([complete(1, "Driver.Packet", 0, 4000), complete(2, "Driver.Present", 3000, 6000)])), encoding="utf-8")
            output = folder / "timeline.html"
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            try:
                result = subprocess.run([sys.executable, trace_timeline.__file__, str(path), "-o", str(output)],
                                        stdout=write_fd, stderr=subprocess.PIPE, timeout=30)
            finally:
                os.close(write_fd)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stderr, b"")
            self.assertTrue(output.is_file())

    def test_write_stdout_ignores_absent_stdout(self):
        original = trace_timeline.sys.stdout
        try:
            trace_timeline.sys.stdout = None
            trace_timeline.write_stdout("output")
        finally:
            trace_timeline.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = trace_timeline.sys.stdout
        try:
            broken = BrokenPipe()
            trace_timeline.sys.stdout = broken
            with patch.object(trace_timeline.os, "open", side_effect=OSError(24, "too many open files")):
                trace_timeline.write_stdout("output")
            self.assertIsNot(trace_timeline.sys.stdout, broken)
            trace_timeline.sys.stdout.flush()
        finally:
            trace_timeline.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = trace_timeline.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            trace_timeline.sys.stdout = broken
            with patch.object(trace_timeline.os, "open", return_value=devnull), \
                    patch.object(trace_timeline.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                trace_timeline.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(trace_timeline.sys.stdout, broken)
            trace_timeline.sys.stdout.flush()
        finally:
            trace_timeline.sys.stdout = original


class BadCompressedCaptureTests(unittest.TestCase):
    def test_cli_bad_gzip_capture_error_names_the_file(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "bad.json.gz"
            path.write_bytes(b"not gzip")
            done = subprocess.run([sys.executable, trace_timeline.__file__, str(path),
                                   "-o", str(Path(directory) / "out.html")],
                                  capture_output=True, text=True, encoding="utf-8", timeout=10)
            self.assertEqual(done.returncode, 2)
            self.assertNotIn("Traceback", done.stderr)
            self.assertIn(str(path), done.stderr)


if __name__ == "__main__":
    unittest.main()
