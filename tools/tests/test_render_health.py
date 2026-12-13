import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import render_health as subject


import struct


class RenderTests(unittest.TestCase):
    def bmp(self, bits, height, pixels):
        return b"BM" + bytes(8) + struct.pack("<IIiiHHI", 54, 40, 1, height, 1, bits, 0) + bytes(20) + pixels

    def test_targets(self):
        from unittest.mock import patch

        result = subject.capture_stats(["draw-selected token=3 submission=5 target=0"])
        self.assertEqual(result["selected_targets"], 0)
        with patch.object(subject, "read_report", return_value={"game": {"titleId": None}}), \
                patch.object(subject, "analyze_rendering", return_value={}), \
                patch.object(sys, "argv", ["render_health", "a", "--baseline", "b"]), \
                patch("sys.stderr"), self.assertRaises(SystemExit) as error:
            subject.main()
        self.assertEqual(error.exception.code, 2)

    def test_orientation(self):
        a = subject.sample(self.bmp(24, 2, bytes(range(8))))
        b = subject.sample(self.bmp(32, -2, bytes([4, 5, 6, 0, 0, 1, 2, 0])))
        self.assertEqual(a["rgb"], b["rgb"])
        self.assertFalse(b["uniform"])
        self.assertTrue(b["zero_high_byte"])
        with self.assertRaises(ValueError):
            subject.sample(self.bmp(24, 2, bytes(5)))

    def test_black(self):
        frame = subject.sample(self.bmp(24, 1, bytes(4)))
        report = subject.read_report(Path(__file__).resolve().parents[2] / "docs/run-report-fixtures/stop-none.json")
        result = subject.analyze_rendering(report, [frame, frame])
        self.assertEqual(result["black"], 2)
        self.assertEqual(result["distinct_rgb"], 1)
        self.assertTrue(result["investigate"])

    def test_draws(self):
        result = subject.capture_stats(["draw-selected token=3 submission=5 target=fa",
                                        "draw-attempt-failed token=3 submission=5"])
        self.assertEqual(result["selected_targets"], 1)
        self.assertEqual(result["draw_submissions"], 1)

    def test_compare_samples_reports_unpaired(self):
        a = subject.sample(self.bmp(24, 1, bytes([1, 2, 3, 0])))
        b = subject.sample(self.bmp(24, 1, bytes([4, 5, 6, 0])))
        more_current = subject.compare_samples([a], [a, b])
        self.assertEqual(more_current, dict(
            compared_samples=1,
            unpaired_baseline=0,
            unpaired_current=1,
            changed_indices=[],
        ))
        more_baseline = subject.compare_samples([a, b, a], [a, a])
        self.assertEqual(more_baseline, dict(
            compared_samples=2,
            unpaired_baseline=1,
            unpaired_current=0,
            changed_indices=[1],
        ))


if __name__ == "__main__":
    unittest.main()
