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
        lines = [
            "[waits] | frequent x100 5s (avg 5 ms, max 5 ms, 2 timeouts, tid 8)",
            "[waits] | slow x10 1s (avg 100 ms, max 100 ms, 1 timeouts, tid 9)",
        ]
        by_max = subject.hotspots(lines)
        by_cumulative = subject.hotspots(lines, sort_by="cumulative")
        self.assertEqual([row["site"] for row in by_max], ["slow", "frequent"])
        self.assertEqual([row["site"] for row in by_cumulative], ["frequent", "slow"])
        self.assertEqual(by_cumulative[0]["total_s"], 5)
        self.assertEqual(by_cumulative[0]["avg_ms"], 5)
        self.assertEqual(by_cumulative[0]["timeouts"], 2)

    def test_wait_log_preserves_site_bars_and_isolates_malformed_records(self):
        lines = [
            "[waits] | read a|b.so+0x1 x3 0.1s (avg 12.1 ms, max 30 ms, "
            "2 timeouts, tid 8) | ordinary x10 0.2s (avg 4 ms, max 40 ms, "
            "1 timeouts, tid 9)",
            "[waits] | broken x4 malformed | healthy x2 1s "
            "(avg 10 ms, max 20 ms, 0 timeouts, tid 10)",
        ]

        rows = subject.hotspots(lines)

        self.assertEqual([row["site"] for row in rows],
                         ["ordinary", "read a|b.so+0x1", "healthy"])
        self.assertEqual(rows[1]["calls"], 3)
        self.assertEqual(rows[1]["timeouts"], 2)
        self.assertEqual(rows[1]["last_tid"], 8)

    def test_wait_log_cli_selects_cumulative_order(self):
        import subprocess
        import tempfile

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            trace = root / "trace.json"
            trace.write_text("[]", encoding="utf-8")
            log = root / "waits.log"
            log.write_text(
                "[waits] | frequent x100 5s (avg 5 ms, max 5 ms, 2 timeouts, tid 8)\n"
                "[waits] | slow x10 1s (avg 100 ms, max 100 ms, 1 timeouts, tid 9)\n",
                encoding="utf-8")
            result = subprocess.run(
                [sys.executable, subject.__file__, str(trace), "--wait-log", str(log),
                 "--wait-sort", "cumulative"],
                capture_output=True, text=True, timeout=10)

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual([row["site"] for row in json.loads(result.stdout)["hotspots"]],
                         ["frequent", "slow"])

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
                                     [dict(site="read", calls=3, total_s=0.1, avg_ms=12.1,
                                           max_ms=30, timeouts=2, last_tid=8)])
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
