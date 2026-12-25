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

    def test_wait_log(self):
        line = "[waits] | read x3 0.1s (avg 12.1 ms, max 30 ms, 2 timeouts, tid 8)"
        self.assertEqual(subject.hotspots([line])[0]["timeouts"], 2)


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


if __name__ == "__main__":
    unittest.main()
