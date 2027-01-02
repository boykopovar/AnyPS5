import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

SCRIPT = 'check_configure_seed.py'
TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
import configure_seed


class Tests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)

    def run_tool(self, *args):
        return subprocess.run([sys.executable, str(TOOLS / SCRIPT), *map(str, args)], capture_output=True,
                              encoding="utf-8", timeout=10, env={**os.environ, "PYTHONIOENCODING": "ascii"})

    def test_filtered_seed_check_reuses_generator_filters_without_writing(self):
        cache, seed = self.root / "cache", self.root / "seed.cmake"
        cache.write_text("//Have include A1.h\nA1:INTERNAL=1\n//Have include A2.h\nA2:INTERNAL=2\n//Have include B1.h\nB1:INTERNAL=3\n", encoding="utf-8")
        filters = ["--include", "A*", "--exclude", "A2"]
        expected = configure_seed.render(configure_seed.selected(configure_seed.checks(cache), ["A*"], ["A2"])).encode()
        seed.write_bytes(expected)
        original = seed.stat().st_mtime_ns
        match = self.run_tool(cache, seed, *filters)
        self.assertEqual((match.returncode, match.stdout.strip()), (0, "1 check results match"))
        self.assertEqual(self.run_tool(cache, seed).returncode, 1)

        cache.write_text(cache.read_text(encoding="utf-8").replace("B1:INTERNAL=3", "B1:INTERNAL=4"), encoding="utf-8")
        self.assertEqual(self.run_tool(cache, seed, *filters).returncode, 0)
        cache.write_text(cache.read_text(encoding="utf-8").replace("A1:INTERNAL=1", "A1:INTERNAL=9"), encoding="utf-8")
        self.assertEqual(self.run_tool(cache, seed, *filters).returncode, 1)
        self.assertEqual(seed.read_bytes(), expected)
        self.assertEqual(seed.stat().st_mtime_ns, original)

    def test_exact_stale_and_missing_are_read_only(self):
        cache, seed = self.root / "缓存.txt", self.root / "seed.cmake"
        cache.write_text("//Have include stdint.h\nHAVE_STDINT_H:INTERNAL=1\n//User option\nOPT:BOOL=ON\n", encoding="utf-8-sig")
        expected = b'set("HAVE_STDINT_H" "1" CACHE INTERNAL "Have include stdint.h")\n'
        seed.write_bytes(expected)
        before = seed.stat().st_mtime_ns
        result = self.run_tool(cache, seed)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(seed.stat().st_mtime_ns, before)
        seed.write_bytes(expected.replace(b'"1"', b'"0"'))
        before = seed.read_bytes()
        self.assertEqual(self.run_tool(cache, seed).returncode, 1)
        self.assertEqual(seed.read_bytes(), before)
        missing = self.root / "absent" / "seed.cmake"
        self.assertEqual(self.run_tool(cache, missing).returncode, 1)
        self.assertFalse(missing.parent.exists())

    def test_invalid_cache_and_empty_seed(self):
        cache, seed = self.root / "cache", self.root / "seed"
        cache.write_bytes(b"\xff")
        result = self.run_tool(cache, seed)
        self.assertEqual(result.returncode, 2)
        self.assertIn(str(cache), result.stderr)
        self.assertFalse(seed.exists())
        cache.write_text("OPT:BOOL=ON\n", encoding="utf-8")
        seed.write_bytes(b"")
        self.assertEqual(self.run_tool(cache, seed).returncode, 0)

    def test_nul_cache_input_is_rejected_without_changing_the_seed(self):
        cache, seed = self.root / "cache", self.root / "seed"
        cache.write_bytes(b"//Test FIRST\nFIRST:INTERNAL=1\n//Test SECOND\nSECOND:INTERNAL=a\0b\n")
        sentinel = b"existing seed\n"
        seed.write_bytes(sentinel)
        result = self.run_tool(cache, seed)
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertEqual(result.stdout, "")
        self.assertIn(f"{cache}:4", result.stderr)
        self.assertIn("NUL byte", result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        self.assertEqual(seed.read_bytes(), sentinel)

    def test_reports_messages_on_stdout(self):
        cache, seed = self.root / "cache", self.root / "seed"
        cache.write_text("//Have include a.h\nHAVE_A_H:INTERNAL=1\n//Have include b.h\nHAVE_B_H:INTERNAL=0\n", encoding="utf-8")
        seed.write_bytes(b'set("HAVE_A_H" "1" CACHE INTERNAL "Have include a.h")\nset("HAVE_B_H" "0" CACHE INTERNAL "Have include b.h")\n')
        result = self.run_tool(cache, seed)
        self.assertEqual((result.returncode, result.stdout.strip()), (0, "2 check results match"))
        seed.write_bytes(b"x")
        result = self.run_tool(cache, seed)
        self.assertEqual((result.returncode, result.stdout.strip()), (1, f"stale seed: {seed}"))
        seed.unlink()
        result = self.run_tool(cache, seed)
        self.assertEqual((result.returncode, result.stdout.strip()), (1, f"missing seed: {seed}"))

    def test_seed_entries_must_be_sorted_by_name(self):
        cache, seed = self.root / "cache", self.root / "seed"
        cache.write_text("//Have include a.h\nHAVE_A_H:INTERNAL=1\n//Have include b.h\nHAVE_B_H:INTERNAL=0\n", encoding="utf-8")
        seed.write_bytes(b'set("HAVE_B_H" "0" CACHE INTERNAL "Have include b.h")\nset("HAVE_A_H" "1" CACHE INTERNAL "Have include a.h")\n')
        self.assertEqual(self.run_tool(cache, seed).returncode, 1)

    def test_literal_at_references_in_seed(self):
        cache, seed = self.root / "cache", self.root / "seed"
        cache.write_bytes(b"//Test VALUE\nVALUE:INTERNAL=@CMAKE_VERSION@\n")
        seed.write_bytes(b'set("VALUE" "@CMAKE_VERSION@" CACHE INTERNAL "Test VALUE")\n')
        self.assertEqual(self.run_tool(cache, seed).returncode, 1)
        seed.write_bytes(b'set("VALUE" "\\@CMAKE_VERSION\\@" CACHE INTERNAL "Test VALUE")\n')
        self.assertEqual(self.run_tool(cache, seed).returncode, 0)

    def test_byte_comparison_rejects_crlf_and_bom_without_rewriting(self):
        cache, seed = self.root / "cache", self.root / "seed"
        cache.write_bytes(b"//Have include a.h\nHAVE_A_H:INTERNAL=1\n")
        canonical = b'set("HAVE_A_H" "1" CACHE INTERNAL "Have include a.h")\n'
        for modified in (canonical.replace(b"\n", b"\r\n"), b"\xef\xbb\xbf" + canonical):
            with self.subTest(modified=modified):
                seed.write_bytes(modified)
                result = self.run_tool(cache, seed)
                self.assertEqual(result.returncode, 1, result.stderr)
                self.assertIn("stale seed", result.stdout)
                self.assertEqual(seed.read_bytes(), modified)

    def test_nonregular_cache_error_names_the_input(self):
        cache = self.root / "cache-dir"
        cache.mkdir()
        seed = self.root / "seed"
        result = self.run_tool(cache, seed)
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, "")
        self.assertIn(str(cache), result.stderr)
        self.assertIn("regular file", result.stderr)

    def test_missing_cache_is_usage_error(self):
        result = self.run_tool(self.root / "nocache", self.root / "seed")
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, "")

    def test_rejects_nonregular_seed(self):
        cache = self.root / "cache"
        cache.write_bytes(b"OPT:BOOL=ON\n")
        result = self.run_tool(cache, os.devnull)
        self.assertEqual(result.returncode, 2)
        self.assertIn(os.devnull, result.stderr)
        self.assertIn("regular file", result.stderr)
        self.assertEqual(result.stdout, "")


    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        cache, seed = self.root / "cache", self.root / "seed"
        cache.write_text("//Have include stdint.h\nHAVE_STDINT_H:INTERNAL=1\n", encoding="utf-8")
        expected = b'set("HAVE_STDINT_H" "1" CACHE INTERNAL "Have include stdint.h")\n'
        for content, code in ((expected, 0), (expected.replace(b'"1"', b'"0"'), 1)):
            with self.subTest(code=code):
                seed.write_bytes(content)
                read_fd, write_fd = os.pipe()
                os.close(read_fd)
                try:
                    result = subprocess.run([sys.executable, str(TOOLS / SCRIPT), str(cache), str(seed)],
                                            stdout=write_fd, stderr=subprocess.PIPE)
                finally:
                    os.close(write_fd)
                self.assertEqual(result.returncode, code, result.stderr)
                self.assertEqual(result.stderr, b"")


class ClosedPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            cache = folder / "CMakeCache.txt"
            cache.write_text("//Test FIRST\nFIRST:INTERNAL=1\n//Test SECOND\nSECOND:INTERNAL=2\n", encoding="utf-8")
            seed = folder / "seed.cmake"
            for options in (["--stdout"], [str(seed)]):
                with self.subTest(options=options):
                    read_fd, write_fd = os.pipe()
                    os.close(read_fd)
                    try:
                        result = subprocess.run([sys.executable, str(TOOLS / "configure_seed.py"), str(cache), *options],
                                                stdout=write_fd, stderr=subprocess.PIPE, timeout=30)
                    finally:
                        os.close(write_fd)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(result.stderr, b"")
                    if options != ["--stdout"]:
                        self.assertTrue(seed.is_file())

    def test_write_stdout_ignores_absent_stdout(self):
        original = configure_seed.sys.stdout
        try:
            configure_seed.sys.stdout = None
            configure_seed.write_stdout("output")
        finally:
            configure_seed.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = configure_seed.sys.stdout
        try:
            broken = BrokenPipe()
            configure_seed.sys.stdout = broken
            with patch.object(configure_seed.os, "open", side_effect=OSError(24, "too many open files")):
                configure_seed.write_stdout("output")
            self.assertIsNot(configure_seed.sys.stdout, broken)
            configure_seed.sys.stdout.flush()
        finally:
            configure_seed.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = configure_seed.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            configure_seed.sys.stdout = broken
            with patch.object(configure_seed.os, "open", return_value=devnull), \
                    patch.object(configure_seed.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                configure_seed.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(configure_seed.sys.stdout, broken)
            configure_seed.sys.stdout.flush()
        finally:
            configure_seed.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
