import hashlib
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

TOOLS = Path(__file__).resolve().parents[1]
TOOL = TOOLS / "relinker_seed_manifest.py"
sys.path.insert(0, str(TOOLS))
import relinker_seed_manifest


class SeedManifestTests(unittest.TestCase):
    def test_generated_corpus_hashes_and_read_only_repetition(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "corpus"
            subprocess.run([sys.executable, str(TOOLS / "relinker_fuzz_seeds.py"), str(output)], check=True, capture_output=True)
            before = {p.name: p.read_bytes() for p in output.iterdir()}
            result = subprocess.run([sys.executable, str(TOOL), str(output)], check=True, capture_output=True, text=True)
            report = json.loads(result.stdout)
            seeds = report["seeds"]
            self.assertGreater(len(seeds), 0)
            self.assertEqual([row["name"] for row in seeds], sorted(before))
            selectors = set()
            for row in seeds:
                data = before[row["name"]]
                self.assertEqual(len(data), row["size"])
                self.assertEqual(hashlib.sha256(data).hexdigest(), row["sha256"])
                self.assertEqual(data[0], row["selector"])
                selectors.add(row["selector"])
            self.assertEqual(selectors, {0, 1, 2, 4})
            repeated = subprocess.run([sys.executable, str(TOOL), str(output)], check=True, capture_output=True, text=True)
            self.assertEqual(json.loads(repeated.stdout), report)
            self.assertEqual({p.name: p.read_bytes() for p in output.iterdir()}, before)

    def test_empty_arbitrary_and_multichunk_files(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            def report():
                result = subprocess.run([sys.executable, str(TOOL), directory], check=True, capture_output=True, text=True)
                return json.loads(result.stdout)["seeds"]
            self.assertEqual(report(), [])
            data = bytes([37]) + bytes(range(256)) * 9000
            (root / "a-日").write_bytes(data)
            (root / "empty").write_bytes(b"")
            self.assertEqual(report(), [
                {"name": "a-日", "selector": 37, "size": len(data), "sha256": hashlib.sha256(data).hexdigest()},
                {"name": "empty", "selector": None, "size": 0, "sha256": hashlib.sha256(b"").hexdigest()}])
            (root / "nested").mkdir()
            result = subprocess.run([sys.executable, str(TOOL), directory], capture_output=True, text=True)
            self.assertEqual(result.returncode, 2)
            self.assertEqual(result.stdout, "")
            self.assertNotIn("Traceback", result.stderr)
            self.assertIn("corpus entry is not a regular file:", result.stderr)
            self.assertIn("nested", result.stderr)

    def test_a_missing_corpus_or_a_file_corpus_is_a_usage_error(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            seed = root / "seed.bin"
            seed.write_bytes(bytes([1]))
            for corpus in (root / "missing", seed):
                with self.subTest(corpus=corpus.name):
                    result = subprocess.run([sys.executable, str(TOOL), str(corpus)], capture_output=True, text=True)
                    self.assertEqual(result.returncode, 2)
                    self.assertEqual(result.stdout, "")
                    self.assertNotIn("Traceback", result.stderr)
                    self.assertIn("relinker_seed_manifest.py: error:", result.stderr)
                    self.assertIn(corpus.name, result.stderr)
            self.assertEqual(sorted(path.name for path in root.iterdir()), ["seed.bin"])

    def test_symlink_in_the_corpus_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            target = root / "target.bin"
            target.write_bytes(bytes([9]) + b"payload")
            try:
                os.symlink(target, root / "link.bin")
            except (OSError, NotImplementedError):
                self.skipTest("symbolic links are not available")
            result = subprocess.run([sys.executable, str(TOOL), directory], capture_output=True, text=True)
            self.assertEqual(result.returncode, 2)
            self.assertEqual(result.stdout, "")
            self.assertNotIn("Traceback", result.stderr)
            self.assertIn("not a regular file", result.stderr)


class DescribeRefusalTests(unittest.TestCase):
    def test_describe_refuses_a_directory(self):
        import importlib.util
        spec = importlib.util.spec_from_file_location('relinker_seed_manifest', TOOL)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        with tempfile.TemporaryDirectory() as directory:
            with self.assertRaisesRegex(ValueError, 'not a regular file'):
                module.describe(Path(directory))


class ClosedPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            corpus = Path(directory) / "corpus"
            corpus.mkdir()
            (corpus / "a.bin").write_bytes(bytes([1]) + b"seed-data")
            (corpus / "b.bin").write_bytes(bytes([4]) + b"more")
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            try:
                result = subprocess.run([sys.executable, str(TOOL), str(corpus)],
                                        stdout=write_fd, stderr=subprocess.PIPE, timeout=30)
            finally:
                os.close(write_fd)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stderr, b"")

    def test_write_stdout_ignores_absent_stdout(self):
        original = relinker_seed_manifest.sys.stdout
        try:
            relinker_seed_manifest.sys.stdout = None
            relinker_seed_manifest.write_stdout("output")
        finally:
            relinker_seed_manifest.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = relinker_seed_manifest.sys.stdout
        try:
            broken = BrokenPipe()
            relinker_seed_manifest.sys.stdout = broken
            with patch.object(relinker_seed_manifest.os, "open", side_effect=OSError(24, "too many open files")):
                relinker_seed_manifest.write_stdout("output")
            self.assertIsNot(relinker_seed_manifest.sys.stdout, broken)
            relinker_seed_manifest.sys.stdout.flush()
        finally:
            relinker_seed_manifest.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = relinker_seed_manifest.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            relinker_seed_manifest.sys.stdout = broken
            with patch.object(relinker_seed_manifest.os, "open", return_value=devnull), \
                    patch.object(relinker_seed_manifest.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                relinker_seed_manifest.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(relinker_seed_manifest.sys.stdout, broken)
            relinker_seed_manifest.sys.stdout.flush()
        finally:
            relinker_seed_manifest.sys.stdout = original


if __name__ == "__main__":
    unittest.main()