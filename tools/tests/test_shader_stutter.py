import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import shader_stutter as subject


from trace_digest import Trace


class StutterTests(unittest.TestCase):
    def trace(self):
        return Trace([dict(ph="i", name="present", ts=t, args=dict(present=i))
                      for i, t in enumerate([0, 20000, 40000])] + [
                          dict(ph="X", tid=1, ts=15000, dur=10000, name="Shader.PrepareArtifact"),
                          dict(ph="X", tid=2, ts=16000, dur=2000, name="Vulkan.GraphicsPipeline.create")])

    def test_inputs(self):
        import gzip
        import subprocess
        import tempfile

        with tempfile.TemporaryDirectory() as directory:
            trace = Path(directory) / "trace.json.gz"
            jobs = Path(directory) / "jobs.json"
            encoded = gzip.compress(b"[]")
            corrupt = encoded[:10] + b"\x07" + encoded[11:]
            for data, records, code in ((encoded, "[]", 0), (encoded, "{}", 2),
                                        (encoded[:-8], "[]", 2), (corrupt, "[]", 2)):
                trace.write_bytes(data)
                jobs.write_text(records, encoding="utf-8")
                run = subprocess.run([sys.executable, subject.__file__, trace, "--jobs", jobs],
                                     capture_output=True, text=True)
                self.assertEqual(run.returncode, code, run.stderr)
                self.assertNotIn("Traceback", run.stderr)
                if data == corrupt:
                    self.assertIn(f"{trace}: invalid gzip data", run.stderr)

    def test_pipeline_events(self):
        self.assertEqual(subject.category("Vulkan.ComputePipeline.pipeline_create"), "create")
        self.assertIsNone(subject.category("unrelated.create"))

    def test_clipping(self):
        result = subject.analyze_stutter(self.trace(), 16)
        self.assertEqual(result["slow_overlap_ms"], 10)
        self.assertEqual(result["slow"][0]["by_phase_ms"]["create"], 2)
        self.assertFalse(subject.analyze_stutter(self.trace(), 20)["slow"])

    def test_queue(self):
        job = dict(shader="a", queued_us=0, start_us=1000, end_us=2000, cache="miss")
        result = subject.analyze_stutter(self.trace(), 16, [job, job, dict(job, cache="hit")])
        self.assertEqual(result["peak_queued"], 2)
        self.assertEqual(result["hit_rate"], 1 / 3)
        self.assertEqual(result["repeated_misses"], {"a": 2})
        with self.assertRaises(ValueError):
            subject.analyze_stutter(self.trace(), 16, [dict(job, end_us=50)])

    def test_unknown(self):
        self.assertIsNone(subject.category("DrawPipeline.Drain.packet"))
        with self.assertRaises(ValueError):
            subject.analyze_stutter(self.trace(), float("nan"))


if __name__ == "__main__":
    unittest.main()
