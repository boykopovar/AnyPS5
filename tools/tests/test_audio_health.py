import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import audio_health as subject


class AudioTests(unittest.TestCase):
    def test_logs(self):
        result = subject.analyze_audio([
            "[ajm] instance 3 opus run flags 0xf: 24 input bytes -> result 0x0, 1 frames, consumed 24, produced 64",
            "[ajm] instance 3 src run flags 0xf: 64 input bytes -> produced 32, 2 ch, 48000 -> 24000 Hz",
            "[audioout] port 2: type 0, 256 samples at 48000 Hz, format 1, device 7",
            "[audioout] port 2: device 7 did not drain in 100 ms; discarded 40 queued bytes (stall 4)"])
        self.assertEqual(result["decoders"]["3/opus"]["bytes"], 64)
        self.assertEqual(result["ports"]["2"]["stall_reports"], 1)
        self.assertEqual(result["ports"]["2"]["last_rate"], 48000)
        self.assertEqual(result["conversions"]["48000 -> 24000 Hz"], 1)

    def test_callbacks(self):
        first = dict(time_ms=0, rate=48000, frames=480, queued_frames=0, first_sample=0)
        second = dict(first, time_ms=15, first_sample=490, audio_pts_ms=70, video_pts_ms=80)
        info = subject.telemetry([first, second])
        self.assertEqual(info["observed"]["skipped_indices"], 10)
        self.assertNotIn("underrun", info["observed"])
        self.assertEqual(info["last_av_ms"], -10)
        self.assertEqual(info["gaps_over_period"], 1)
        with self.assertRaises(ValueError):
            subject.telemetry([second, first])

    def test_callback_limits(self):
        row = dict(time_ms=0, rate=48000, frames=480, queued_frames=0)
        info = subject.telemetry(iter([
            dict(row, audio_pts_ms=0, video_pts_ms=5),
            dict(row, audio_pts_ms=3, video_pts_ms=1),
            row]))
        self.assertEqual(info["peak_abs_av_ms"], 5)
        self.assertEqual(info["last_av_ms"], 2)
        for rows in ([dict(row, time_ms=-1e308), dict(row, time_ms=1e308)],
                     [dict(row, audio_pts_ms=-1e308, video_pts_ms=1e308)],
                     [dict(row, rate=1, queued_frames=10**305)] * 2):
            with self.subTest(rows=rows), self.assertRaises(ValueError):
                subject.telemetry(rows)

    def test_unknown(self):
        self.assertIsNone(subject.telemetry([])["mean_queue_ms"])
        self.assertEqual(subject.analyze_audio(["noise"])["decoders"], {})


if __name__ == "__main__":
    unittest.main()
