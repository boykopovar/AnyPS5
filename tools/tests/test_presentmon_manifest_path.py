import hashlib
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
import presentmon_compare


class PresentmonManifestPathTests(unittest.TestCase):
    def test_malformed_or_invalid_manifest_names_the_manifest(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "captures"
            root.mkdir()
            cases = (
                (b"{not json", "Expecting property name"),
                (b"\xff\xfe not json", "utf-8"),
                (b'{"format": "not-a-presentmon-series"}', "expected PresentMon manifest format"),
            )
            for raw, expected in cases:
                with self.subTest(expected=expected):
                    path = root / "series.json"
                    path.write_bytes(raw)
                    digest = hashlib.sha256(raw).hexdigest()
                    with self.assertRaises(ValueError) as caught:
                        presentmon_compare.compare_presentmon_series(path, digest)
                    self.assertIn(str(path), str(caught.exception))
                    self.assertIn(expected, str(caught.exception))
                    result = subprocess.run(
                        [sys.executable, str(TOOLS / "benchmark_compare.py"), "compare-presentmon", str(path), "--sha256", digest],
                        capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=30)
                    self.assertEqual(result.returncode, 2)
                    self.assertIn(str(path), result.stderr)
                    self.assertIn(expected, result.stderr)
                    self.assertNotIn("Traceback", result.stderr)


if __name__ == "__main__":
    unittest.main()
