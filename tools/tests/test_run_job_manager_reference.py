import io
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import run_job_manager_reference


class CliPathTests(unittest.TestCase):
    def test_resolve_existing_cli_path_returns_a_present_file(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'tool.exe'
            path.write_text('x', encoding='utf-8')
            self.assertEqual(run_job_manager_reference.resolve_existing_cli_path(path), path.resolve())

    def test_resolve_existing_cli_path_refuses_a_missing_file(self):
        with tempfile.TemporaryDirectory() as directory:
            with self.assertRaises(FileNotFoundError):
                run_job_manager_reference.resolve_existing_cli_path(Path(directory) / 'missing.exe')

    @unittest.skipIf(os.name == 'nt', 'symbolic link loops need POSIX symlinks here')
    def test_resolve_cli_path_refuses_a_symbolic_link_loop(self):
        with tempfile.TemporaryDirectory() as directory:
            loop = Path(directory) / 'tool'
            os.symlink(loop, loop)
            with self.assertRaisesRegex(ValueError, 'symbolic link loop'):
                run_job_manager_reference.resolve_cli_path(loop)


class ClosedPipeTests(unittest.TestCase):
    @unittest.skipUnless(sys.platform in ("win32", "linux"), "the reference adapter runs only on Windows and Linux")
    def test_closed_output_pipe_keeps_the_real_error_without_a_pipe_error(self):
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            build = folder / "build"
            build.mkdir()
            relinker = folder / "relinker"
            relinker.write_bytes(b"")
            toolchain = folder / "toolchain"
            toolchain.mkdir()
            output = folder / "output"
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            try:
                result = subprocess.run([sys.executable, str(Path(run_job_manager_reference.__file__)), "--host",
                                         "--build", str(build), "--relinker", str(relinker), "--toolchain", str(toolchain),
                                         "--output", str(output)],
                                        stdout=write_fd, stderr=subprocess.PIPE, timeout=30)
            finally:
                os.close(write_fd)
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertIn(b"Build the job_manager_reference target first", result.stderr)
            for unexpected in (b"Invalid argument", b"Broken pipe", b"Traceback", b"Exception ignored"):
                self.assertNotIn(unexpected, result.stderr)
            self.assertTrue(output.is_dir())

    def test_write_stdout_ignores_absent_stdout(self):
        original = run_job_manager_reference.sys.stdout
        try:
            run_job_manager_reference.sys.stdout = None
            run_job_manager_reference.write_stdout("output")
        finally:
            run_job_manager_reference.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = run_job_manager_reference.sys.stdout
        try:
            broken = BrokenPipe()
            run_job_manager_reference.sys.stdout = broken
            with patch.object(run_job_manager_reference.os, "open", side_effect=OSError(24, "too many open files")):
                run_job_manager_reference.write_stdout("output")
            self.assertIsNot(run_job_manager_reference.sys.stdout, broken)
            run_job_manager_reference.sys.stdout.flush()
        finally:
            run_job_manager_reference.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = run_job_manager_reference.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            run_job_manager_reference.sys.stdout = broken
            with patch.object(run_job_manager_reference.os, "open", return_value=devnull), \
                    patch.object(run_job_manager_reference.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                run_job_manager_reference.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(run_job_manager_reference.sys.stdout, broken)
            run_job_manager_reference.sys.stdout.flush()
        finally:
            run_job_manager_reference.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
