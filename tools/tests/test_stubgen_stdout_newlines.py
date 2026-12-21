import io
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

tools = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(tools))
import stubgen


class StubgenStdoutNewlineTests(unittest.TestCase):
    def run_stubgen(self, *extra):
        with tempfile.TemporaryDirectory() as d:
            nids = Path(d) / "nids.txt"
            nids.write_bytes(b"AC1FtjqMCL0\n")
            return subprocess.run(
                [sys.executable, str(tools / "stubgen.py"), "--module", "libkernel", "--nids", str(nids)] + list(extra),
                capture_output=True,
                check=True,
            )

    def test_code_on_stdout_uses_lf(self):
        result = self.run_stubgen()
        self.assertIn(b"\n", result.stdout)
        self.assertNotIn(b"\r\n", result.stdout)

    def test_td_only_on_stdout_uses_lf(self):
        result = self.run_stubgen("--td-only")
        self.assertIn(b"\n", result.stdout)
        self.assertNotIn(b"\r\n", result.stdout)

    def test_td_on_stderr_uses_lf(self):
        result = self.run_stubgen()
        self.assertIn(b"\n", result.stderr)
        self.assertNotIn(b"\r\n", result.stderr)


class ClosedPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)
            nids = folder / "nids.txt"
            nids.write_bytes(b"AC1FtjqMCL0\n")
            output = folder / "Export.cpp"
            for options in ([], ["--td-only"], ["--out", str(output)]):
                with self.subTest(options=options):
                    read_fd, write_fd = os.pipe()
                    os.close(read_fd)
                    try:
                        result = subprocess.run([sys.executable, str(tools / "stubgen.py"), "--module", "libkernel",
                                                 "--nids", str(nids), *options],
                                                stdout=write_fd, stderr=subprocess.PIPE, timeout=30)
                    finally:
                        os.close(write_fd)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertNotIn(b"Traceback", result.stderr)
                    self.assertNotIn(b"Exception ignored", result.stderr)
                    if options == ["--out", str(output)]:
                        self.assertTrue(output.is_file())

    def test_closed_output_pipe_sharing_stderr_keeps_the_exit_status(self):
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)
            nids = folder / "nids.txt"
            nids.write_bytes(b"AC1FtjqMCL0\n")
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            try:
                result = subprocess.run([sys.executable, str(tools / "stubgen.py"), "--module", "libkernel", "--nids", str(nids)],
                                        stdout=write_fd, stderr=write_fd, timeout=30)
            finally:
                os.close(write_fd)
            self.assertEqual(result.returncode, 0)

    def test_write_stream_ignores_absent_stdout(self):
        original = stubgen.sys.stdout
        try:
            stubgen.sys.stdout = None
            stubgen.write_stream("stdout", "output")
        finally:
            stubgen.sys.stdout = original

    def test_write_stream_ignores_absent_stderr(self):
        original = stubgen.sys.stderr
        try:
            stubgen.sys.stderr = None
            stubgen.write_stream("stderr", "output")
        finally:
            stubgen.sys.stderr = original

    def test_write_stream_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = stubgen.sys.stdout
        try:
            broken = BrokenPipe()
            stubgen.sys.stdout = broken
            with patch.object(stubgen.os, "open", side_effect=OSError(24, "too many open files")):
                stubgen.write_stream("stdout", "output")
            self.assertIsNot(stubgen.sys.stdout, broken)
            stubgen.sys.stdout.flush()
        finally:
            stubgen.sys.stdout = original

    def test_write_stream_discards_pending_stderr_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = stubgen.sys.stderr
        try:
            broken = BrokenPipe()
            stubgen.sys.stderr = broken
            with patch.object(stubgen.os, "open", side_effect=OSError(24, "too many open files")):
                stubgen.write_stream("stderr", "output")
            self.assertIsNot(stubgen.sys.stderr, broken)
            stubgen.sys.stderr.flush()
        finally:
            stubgen.sys.stderr = original

    def test_write_stream_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = stubgen.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            stubgen.sys.stdout = broken
            with patch.object(stubgen.os, "open", return_value=devnull), \
                    patch.object(stubgen.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                stubgen.write_stream("stdout", "output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(stubgen.sys.stdout, broken)
            stubgen.sys.stdout.flush()
        finally:
            stubgen.sys.stdout = original

    def test_write_stream_discards_pending_stderr_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = stubgen.sys.stderr
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            stubgen.sys.stderr = broken
            with patch.object(stubgen.os, "open", return_value=devnull), \
                    patch.object(stubgen.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                stubgen.write_stream("stderr", "output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(stubgen.sys.stderr, broken)
            stubgen.sys.stderr.flush()
        finally:
            stubgen.sys.stderr = original


if __name__ == "__main__":
    unittest.main()
