import io
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import relinker_fuzz_seeds


class RelinkerFuzzConfigurationsTests(unittest.TestCase):
    def test_opt_in_corpus_covers_every_configuration_and_preserves_default_seeds(self):
        expected = {(target, intel, validation) for target in range(3) for intel in (False, True) for validation in range(3)}
        images = dict(relinker_fuzz_seeds.images())
        self.assertTrue(images)
        self.assertEqual(relinker_fuzz_seeds.SELECTORS, (0, 1, 2, 4))
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for all_configurations in (False, True):
                output = root / ("all" if all_configurations else "default")
                command = [sys.executable, str(Path(relinker_fuzz_seeds.__file__)), str(output)]
                result = subprocess.run(command + (["--all-configurations"] if all_configurations else []),
                                        capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=20)
                self.assertEqual(result.returncode, 0, result.stderr)
                count = 18 if all_configurations else 4
                self.assertEqual(len(list(output.iterdir())), len(images) * count)
                for name, image in images.items():
                    configurations = set()
                    selectors = set()
                    for seed in output.glob(name + "-*"):
                        data = seed.read_bytes()
                        selector = data[0]
                        self.assertEqual(seed.name, name + "-" + str(selector))
                        self.assertEqual(data[1:], image)
                        selectors.add(selector)
                        configurations.add((selector % 3, bool(selector & 4), (selector >> 3) % 3))
                    if all_configurations:
                        self.assertEqual(configurations, expected)
                    else:
                        self.assertEqual(selectors, {0, 1, 2, 4})


    def test_all_configurations_reports_invalid_output_without_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            existing = Path(directory) / "existing.bin"
            existing.write_bytes(b"preserve output")
            for output in (existing, existing / "child"):
                with self.subTest(output=output):
                    result = subprocess.run([sys.executable, relinker_fuzz_seeds.__file__, str(output), "--all-configurations"],
                                            capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=5)
                    self.assertEqual(result.returncode, 2, result.stderr)
                    self.assertEqual(result.stdout, "")
                    self.assertNotIn("Traceback", result.stderr)
                    self.assertEqual(existing.read_bytes(), b"preserve output")


class ClosedPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "corpus"
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            try:
                result = subprocess.run([sys.executable, str(Path(relinker_fuzz_seeds.__file__)), str(output)],
                                        stdout=write_fd, stderr=subprocess.PIPE, timeout=60)
            finally:
                os.close(write_fd)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertNotIn(b"Traceback", result.stderr)
            self.assertNotIn(b"Exception ignored", result.stderr)
            self.assertTrue(any(output.iterdir()))

    def test_write_stdout_ignores_absent_stdout(self):
        original = relinker_fuzz_seeds.sys.stdout
        try:
            relinker_fuzz_seeds.sys.stdout = None
            relinker_fuzz_seeds.write_stdout("output")
        finally:
            relinker_fuzz_seeds.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = relinker_fuzz_seeds.sys.stdout
        try:
            broken = BrokenPipe()
            relinker_fuzz_seeds.sys.stdout = broken
            with patch.object(relinker_fuzz_seeds.os, "open", side_effect=OSError(24, "too many open files")):
                relinker_fuzz_seeds.write_stdout("output")
            self.assertIsNot(relinker_fuzz_seeds.sys.stdout, broken)
            relinker_fuzz_seeds.sys.stdout.flush()
        finally:
            relinker_fuzz_seeds.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = relinker_fuzz_seeds.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            relinker_fuzz_seeds.sys.stdout = broken
            with patch.object(relinker_fuzz_seeds.os, "open", return_value=devnull), \
                    patch.object(relinker_fuzz_seeds.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                relinker_fuzz_seeds.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(relinker_fuzz_seeds.sys.stdout, broken)
            relinker_fuzz_seeds.sys.stdout.flush()
        finally:
            relinker_fuzz_seeds.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
