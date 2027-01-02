import json
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import sync_dependencies as subject


from trace_digest import Trace


class DependencyTests(unittest.TestCase):
    def wait(self, a, b, kind="mutex", timed=False):
        return dict(thread=a, owner=b, kind=kind, timed=timed, resource="r", ms=35)

    def test_labels(self):
        waits = [self.wait("a", "a", "recursive"), self.wait("café", "café", "mutex")]
        graph = subject.dot(dict(batches=[], snapshot=waits))
        self.assertNotIn("recursive", graph)
        self.assertIn('"tid café" -> "tid café"', graph)

    def test_cycle(self):
        waits = [self.wait("a", "b"), self.wait("b", "a", "join"), self.wait("c", "a")]
        self.assertTrue(subject.wait_cycles(waits)[0]["ownership"])
        waits[1] = self.wait("b", "a", "event", True)
        cycle, = subject.wait_cycles(waits)
        self.assertFalse(cycle["ownership"])
        self.assertTrue(cycle["timed"])

    def test_dot_highlights_only_cycle_edges_and_labels_minimum_duration(self):
        waits = [
            dict(self.wait("a", "b"), ms=12),
            dict(self.wait("b", "a", timed=True), ms=7),
            dict(self.wait("c", "a"), ms=22),
        ]
        cycles = subject.wait_cycles(waits)
        graph = subject.dot(dict(batches=[], snapshot=waits, cycles=cycles))

        self.assertIn('"tid a" -> "tid b" [label="mutex r (cycle min 7 ms)",style=solid,color=red,penwidth=2];', graph)
        self.assertIn('"tid b" -> "tid a" [label="mutex r (cycle min 7 ms)",style=dashed,color=red,penwidth=2];', graph)
        self.assertIn('"tid c" -> "tid a" [label="mutex r",style=solid];', graph)
        self.assertNotIn('"tid c" -> "tid a" [label="mutex r (cycle', graph)

    def test_no_cycle(self):
        self.assertFalse(subject.wait_cycles([self.wait("a", "a", "recursive"), self.wait("b", None)]))
        with self.assertRaises(ValueError):
            subject.wait_cycles([self.wait("a", "a")] * 2)

    def test_ids(self):
        events = [dict(ph="M", name="thread_name", tid=1, args=dict(name="gpu")),
                  dict(ph="X", name="batch", tid=1, ts=8, dur=1, args=dict(batch=2)),
                  dict(ph="X", name="draw", tid=3, ts=1, dur=2, args=dict(batch=2)),
                  dict(ph="X", name="draw", tid=3, ts=1, dur=2, args=dict(batch=3))]
        graph = subject.dependency_graph(Trace(events))
        self.assertEqual(graph["batches"][0]["gap_us"], 5)
        self.assertEqual(graph["without_gpu"], [3])
        self.assertIn("-> b0", subject.dot(dict(graph, snapshot=[])))
        self.assertEqual(subject.dependency_graph(Trace(events + [events[1]]))["ambiguous"], [2])

    def test_critical_path(self):
        a = dict(name="submit", lane="cpu", start_us=0, end_us=3, signals=["f:1"])
        b = dict(a, lane="gpu", end_us=5, signals=["s:1"])
        c = dict(name="consume", lane="gpu", start_us=6, end_us=9, waits=["f:1", "s:1", "other"])
        graph = subject.linked_operations([c, b, a])
        self.assertEqual(graph["critical_path"], [1, 0])
        self.assertEqual(graph["path_work_us"], 8)
        self.assertEqual(graph["external"][0]["token"], "other")
        self.assertIn("op1 -> op0", subject.dot(dict(synchronization=graph, batches=[], snapshot=[])))
        with self.assertRaises(ValueError):
            subject.linked_operations([a, a])
        with self.assertRaises(ValueError):
            subject.linked_operations([a, dict(c, start_us=2)])

    def test_critical_path_reports_work_elapsed_span_and_unique_pair_gaps(self):
        producer = dict(name="producer", lane="cpu", start_us=0, end_us=5,
                        signals=["first", "second"])
        consumer = dict(name="consumer", lane="gpu", start_us=6, end_us=9,
                        waits=["first", "second"])
        graph = subject.linked_operations([producer, consumer])
        self.assertEqual(len(graph["links"]), 2)
        self.assertEqual(graph["path_work_us"], 8)
        self.assertEqual(graph["path_elapsed_us"], 9)
        self.assertEqual(graph["path_gap_us"], 1)

        single = subject.linked_operations([dict(producer, signals=[])])
        self.assertEqual((single["path_work_us"], single["path_elapsed_us"], single["path_gap_us"]),
                         (5, 5, 0))
        empty = subject.linked_operations([])
        self.assertEqual((empty["path_work_us"], empty["path_elapsed_us"], empty["path_gap_us"]),
                         (0, 0, 0))

    def test_dot_shows_deduplicated_external_wait_nodes(self):
        token = 'fence "quoted"'
        rows = [
            dict(name="first", lane="cpu", start_us=0, end_us=2,
                 waits=[token, token]),
            dict(name="second", lane="gpu", start_us=3, end_us=7,
                 waits=[token]),
        ]
        graph = subject.linked_operations(rows)
        before = (graph["critical_path"], graph["path_work_us"])
        self.assertEqual(before, ([1], 4))

        rendered = subject.dot(dict(synchronization=graph, batches=[], snapshot=[]))

        self.assertEqual(rendered.count("ext0 ["), 1)
        self.assertNotIn("ext1 [", rendered)
        self.assertIn('ext0 [label="external fence \\\"quoted\\\"",shape=box,style=dashed];', rendered)
        self.assertIn("ext0 -> op0 [style=dashed];", rendered)
        self.assertIn("ext0 -> op1 [style=dashed];", rendered)
        self.assertEqual(rendered.count("style=dashed"), 3)
        self.assertEqual((graph["critical_path"], graph["path_work_us"]), before)

    def test_wait_ordering_compares_mixed_timestamps_before_subtraction(self):
        time = 2 ** 53
        producer = dict(name="producer", lane="cpu", start_us=time - 2,
                        end_us=time + 1, signals=["fence"])
        consumer = dict(name="consumer", lane="gpu", start_us=float(time),
                        end_us=time + 4, waits=["fence"])
        for rows in ([producer, consumer], [consumer, producer]):
            with self.subTest(order=[row["name"] for row in rows]):
                with self.assertRaisesRegex(ValueError, "wait precedes producer completion"):
                    subject.linked_operations(rows)

        touching = subject.linked_operations([
            dict(producer, end_us=time),
            dict(consumer, end_us=time + 4),
        ])
        self.assertEqual(touching["links"][0]["gap_us"], 0)
        fractional = subject.linked_operations([
            dict(producer, start_us=7, end_us=10),
            dict(consumer, start_us=10.25, end_us=14.25),
        ])
        self.assertEqual(fractional["links"][0]["gap_us"], 0.25)

    def test_nonfinite_derived_costs_fail_before_writing_reports(self):
        import gzip
        import subprocess
        import tempfile

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            trace = root / "trace.json.gz"
            trace.write_bytes(gzip.compress(b"[]"))
            cases = [
                ([dict(lane="cpu", name="wide", start_us=-1e308, end_us=1e308)], "duration"),
                ([dict(lane="cpu", name="source", start_us=-1e308, end_us=-9e307,
                       signals=["f"]),
                  dict(lane="gpu", name="target", start_us=9.5e307, end_us=1e308,
                       waits=["f"])], "gap"),
                ([dict(lane="cpu", name="source", start_us=-1e308, end_us=0,
                       signals=["f"]),
                  dict(lane="gpu", name="target", start_us=0, end_us=1e308,
                       waits=["f"])], "accumulated cost"),
            ]
            for index, (operations, diagnostic) in enumerate(cases):
                sidecar = root / f"operations-{index}.json"
                sidecar.write_text(json.dumps(operations), encoding="utf-8")
                dot = root / f"report-{index}.dot"
                run = subprocess.run(
                    [sys.executable, subject.__file__, str(trace), "--operations", str(sidecar),
                     "--dot", str(dot)], capture_output=True, text=True, timeout=10)
                self.assertEqual(run.returncode, 2, run.stderr)
                self.assertEqual(run.stdout, "")
                self.assertIn(diagnostic, run.stderr)
                self.assertFalse(dot.exists())

            finite = [dict(lane="cpu", name="cross-zero", start_us=-1e100,
                           end_us=1e100)]
            sidecar = root / "finite-operations.json"
            sidecar.write_text(json.dumps(finite), encoding="utf-8")
            dot = root / "finite.dot"
            run = subprocess.run(
                [sys.executable, subject.__file__, str(trace), "--operations", str(sidecar),
                 "--dot", str(dot)], capture_output=True, text=True, timeout=10)
            self.assertEqual(run.returncode, 0, run.stderr)
            result = json.loads(run.stdout, parse_constant=lambda value: self.fail(value))
            self.assertEqual(result["synchronization"]["path_work_us"], 2e100)
            self.assertTrue(dot.is_file())

    def test_dot_encoding_failure_leaves_output_path_available(self):
        import subprocess
        import tempfile

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            trace = root / "trace.json"
            trace.write_text("[]", encoding="utf-8")
            sidecar = root / "operations.json"
            output = root / "report.dot"
            command = [sys.executable, subject.__file__, str(trace), "--operations", str(sidecar),
                       "--dot", str(output)]

            sidecar.write_text(json.dumps([
                dict(name="bad\ud800", lane="cpu", start_us=0, end_us=1)]), encoding="utf-8")
            invalid = subprocess.run(command, capture_output=True, text=True, timeout=10)
            self.assertEqual(invalid.returncode, 2, invalid.stderr)
            self.assertIn(str(output), invalid.stderr)
            self.assertIn("UTF-8", invalid.stderr)
            self.assertNotIn("Traceback", invalid.stderr)
            self.assertFalse(output.exists())

            sidecar.write_text(json.dumps([
                dict(name="café", lane="cpu", start_us=0, end_us=1)]), encoding="utf-8")
            valid = subprocess.run(command, capture_output=True, text=True, timeout=10)
            self.assertEqual(valid.returncode, 0, valid.stderr)
            graph = output.read_bytes()
            self.assertIn("café".encode("utf-8"), graph)

            existing = subprocess.run(command, capture_output=True, text=True, timeout=10)
            self.assertEqual(existing.returncode, 2, existing.stderr)
            self.assertEqual(output.read_bytes(), graph)

    def test_truncated_and_corrupt_gzip_traces_fail_cleanly(self):
        import gzip
        import subprocess
        import tempfile

        with tempfile.TemporaryDirectory() as directory:
            trace = Path(directory) / "trace.json.gz"
            encoded = gzip.compress(b"[]")
            corrupt = encoded[:10] + b"\x07" + encoded[11:]
            for data in (encoded[:-8], corrupt):
                trace.write_bytes(data)
                run = subprocess.run([sys.executable, subject.__file__, str(trace)],
                                     capture_output=True, text=True, timeout=10)
                self.assertEqual(run.returncode, 2, run.stderr)
                self.assertIn(f"{trace}: invalid gzip data", run.stderr)
                self.assertNotIn("Traceback", run.stderr)

    def test_malformed_snapshot_and_operations_inputs_are_rejected(self):
        import subprocess
        import tempfile

        for bad in ({}, "text", [None], [{"thread": "a"}]):
            with self.assertRaises(ValueError):
                subject.wait_cycles(bad)
        for bad in ({}, "text", [None], [{"lane": "cpu"}]):
            with self.assertRaises(ValueError):
                subject.linked_operations(bad)

        with tempfile.TemporaryDirectory() as directory:
            trace = Path(directory) / "trace.json"
            trace.write_text("[]", encoding="utf-8")
            for flag, payload in (("--snapshot", "{}"),
                                  ("--operations", "{}"),
                                  ("--snapshot", '[{"thread":"a","thread":"b","kind":"mutex","resource":"r","owner":null,"ms":1,"timed":false}]'),
                                  ("--operations", '[{"lane":"cpu","name":"op","start_us":0,"end_us":NaN}]')):
                sidecar = Path(directory) / "sidecar.json"
                sidecar.write_text(payload, encoding="utf-8")
                run = subprocess.run([sys.executable, subject.__file__, str(trace), flag, str(sidecar)],
                                     capture_output=True, text=True, timeout=10)
                self.assertEqual(run.returncode, 2, run.stdout + run.stderr)
                self.assertNotIn("Traceback", run.stderr)

    def test_out_of_order_events_and_waits_produce_deterministic_output(self):
        meta = dict(ph="M", name="thread_name", tid=1, args=dict(name="gpu"))
        events = [
            dict(ph="X", name="batch", tid=1, ts=20, dur=3, args=dict(batch=2)),
            dict(ph="X", name="batch", tid=1, ts=10, dur=2, args=dict(batch="alpha")),
            dict(ph="X", name="draw2", tid=3, ts=15, dur=2, args=dict(batch=2)),
            dict(ph="X", name="draw1", tid=2, ts=12, dur=1, args=dict(batch=2)),
            dict(ph="X", name="orphan_a", tid=3, ts=1, dur=1, args=dict(batch="z")),
            dict(ph="X", name="orphan_b", tid=3, ts=1, dur=1, args=dict(batch=1)),
        ]
        forward = subject.dependency_graph(Trace([meta] + events))
        reversed_graph = subject.dependency_graph(Trace([meta] + list(reversed(events))))
        self.assertEqual(forward, reversed_graph)
        self.assertEqual([item["batch"] for item in forward["batches"]], ["alpha", 2])
        self.assertEqual(forward["without_gpu"], [1, "z"])
        self.assertEqual(subject.dot(dict(forward, snapshot=[])), subject.dot(dict(reversed_graph, snapshot=[])))

        waits = [self.wait("b", "a"), self.wait("a", "b")]
        self.assertEqual(subject.wait_cycles(waits), subject.wait_cycles(list(reversed(waits))))
        self.assertEqual([r["thread"] for r in subject.wait_cycles(waits)[0]["waits"]], ["a", "b"])

    def test_duplicate_operation_wait_tokens_are_deduplicated(self):
        a = dict(name="submit", lane="cpu", start_us=0, end_us=3, signals=["f:1"])
        b = dict(name="consume", lane="gpu", start_us=4, end_us=6, waits=["f:1", "f:1", "ext", "ext"])
        graph = subject.linked_operations([a, b])
        self.assertEqual(len(graph["links"]), 1)
        self.assertEqual(len(graph["external"]), 1)

    def test_wait_log(self):
        line = "[waits] | read x3 0.1s (avg 12.1 ms, max 30 ms, 2 timeouts, tid 8)"
        self.assertEqual(subject.hotspots([line])[0]["timeouts"], 2)

    def test_wait_log_encodings_are_read_or_refused(self):
        import subprocess
        import tempfile

        line = "[waits] | read x3 0.1s (avg 12.1 ms, max 30 ms, 2 timeouts, tid 8)\r\n"
        with tempfile.TemporaryDirectory() as directory:
            trace = Path(directory) / "trace.json"
            trace.write_text("[]", encoding="utf-8")
            log = Path(directory) / "waits.log"
            command = [sys.executable, subject.__file__, str(trace), "--wait-log", str(log)]
            for encoding in ("utf-8", "utf-8-sig"):
                with self.subTest(encoding=encoding):
                    log.write_bytes(line.encode(encoding))
                    result = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", timeout=10)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(json.loads(result.stdout)["hotspots"],
                                     [dict(site="read", calls=3, max_ms=30, timeouts=2, last_tid=8)])
            log.write_bytes(line.encode("utf-16"))
            result = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", timeout=10)
            self.assertEqual(result.returncode, 2, result.stdout)
            self.assertEqual(result.stdout, "")
            self.assertIn("is UTF-16, as Windows PowerShell 5.1 writes", " ".join(result.stderr.split()))
            self.assertNotIn("Traceback", result.stderr)


class ClosedPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        import os
        import subprocess
        import tempfile

        with tempfile.TemporaryDirectory() as directory:
            trace = Path(directory) / "trace.json"
            trace.write_text("[]", encoding="utf-8")
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            try:
                result = subprocess.run([sys.executable, subject.__file__, str(trace)],
                                        stdout=write_fd, stderr=subprocess.PIPE)
            finally:
                os.close(write_fd)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stderr, b"")

    def test_write_stdout_ignores_absent_stdout(self):
        original = subject.sys.stdout
        try:
            subject.sys.stdout = None
            subject.write_stdout("output")
        finally:
            subject.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = subject.sys.stdout
        try:
            broken = BrokenPipe()
            subject.sys.stdout = broken
            with patch.object(subject.os, "open", side_effect=OSError(24, "too many open files")):
                subject.write_stdout("output")
            self.assertIsNot(subject.sys.stdout, broken)
            subject.sys.stdout.flush()
        finally:
            subject.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        import os

        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = subject.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            subject.sys.stdout = broken
            with patch.object(subject.os, "open", return_value=devnull), \
                    patch.object(subject.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                subject.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(subject.sys.stdout, broken)
            subject.sys.stdout.flush()
        finally:
            subject.sys.stdout = original

    def test_equal_cost_predecessors_use_lowest_operation_index_independent_of_wait_order(self):
        first = dict(name="first", lane="cpu", start_us=0, end_us=3, signals=["first"])
        second = dict(name="second", lane="cpu", start_us=0, end_us=3, signals=["second"])
        consumer = dict(name="consumer", lane="gpu", start_us=4, end_us=6)
        graphs = [subject.linked_operations([first, second, dict(consumer, waits=tokens)])
                  for tokens in (["first", "second"], ["second", "first"])]
        for graph, tokens in zip(graphs, (["first", "second"], ["second", "first"])):
            self.assertEqual(graph["critical_path"], [0, 2])
            self.assertEqual(graph["path_work_us"], 5)
            self.assertEqual([link["token"] for link in graph["links"]], tokens)
        self.assertEqual(graphs[0]["critical_path"], graphs[1]["critical_path"])


if __name__ == "__main__":
    unittest.main()
