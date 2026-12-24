import contextlib
import io
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import relinker_benchmark


class ArgumentTests(unittest.TestCase):
    def rejected(self, *arguments):
        errors = io.StringIO()
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(errors):
            with self.assertRaises(SystemExit) as stopped:
                relinker_benchmark.main([str(argument) for argument in arguments])
        self.assertEqual(stopped.exception.code, 2)
        return errors.getvalue()

    def test_rejects_unusable_code_sizes(self):
        for size in ("0", "-1", "nan", "inf", "1e308", "0.0001"):
            with self.subTest(size=size):
                self.assertIn("--code-mib: code size", self.rejected(f"--code-mib={size}", "--write", "unused.elf"))

    def test_rejects_a_missing_relinker_before_generating(self):
        with tempfile.TemporaryDirectory() as directory, patch.object(relinker_benchmark, "generate") as generate:
            for path in (Path(directory) / "missing", Path(directory)):
                with self.subTest(path=path):
                    self.assertIn("--relinker is not a file", self.rejected("--relinker", path))
            generate.assert_not_called()

    def test_requires_a_relinker_or_an_output_before_generating(self):
        with patch.object(relinker_benchmark, "generate") as generate:
            self.assertIn("--relinker or --write is required", self.rejected())
            generate.assert_not_called()

    def test_reports_an_unwritable_output(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "missing" / "large.elf"
            self.assertIn("--write: ", self.rejected("--code-mib", "0.01", "--write", output))

    def test_writes_the_generated_image(self):
        with tempfile.TemporaryDirectory() as directory, contextlib.redirect_stdout(io.StringIO()):
            output = Path(directory) / "large.elf"
            self.assertEqual(relinker_benchmark.main(["--code-mib", "0.01", "--write", str(output)]), 0)
            self.assertEqual(output.read_bytes(), relinker_benchmark.generate(0.01))


if __name__ == "__main__":
    unittest.main()
