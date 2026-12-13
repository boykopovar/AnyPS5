import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import memory_lifetimes as subject


class LifetimeTests(unittest.TestCase):
    def trace(self, *lines):
        return subject.iter_events("[memory] " + line for line in lines)

    def test_interval(self):
        trace = self.trace("map anon 0x0+0x100", "unmap 0x10+0xf0", "unmap 0x0+0x10")
        group = subject.analyze_lifetimes(trace, start=2, end=3)["groups"]["guest"]
        self.assertEqual((group["peak_bytes"], group["end_bytes"]), (16, 0))

    def test_reservation(self):
        trace = self.trace("reserve 0x0+0x100", "map anon 0x10+0x10", "unmap 0x0+0x100")
        result = subject.analyze_lifetimes(trace)
        self.assertEqual(result["warnings"], [])
        self.assertEqual(result["groups"]["guest"]["peak_bytes"], 256)
        self.assertEqual(result["groups"]["guest"]["end_bytes"], 0)

    def test_disordered_ranges(self):
        result = subject.analyze_lifetimes(self.trace(
            "map anon 0x60+0x20", "reserve 0x0+0x20", "map anon 0x30+0x20",
            "map file 0x10+0x60", "unmap 0x20+0x40"))
        self.assertEqual([(a, b, line) for a, b, _, line in result["live_ranges"]],
                         [(0, 16, 2), (16, 32, 4), (96, 112, 4), (112, 128, 1)])
        self.assertEqual(sorted(w["previous"] for w in result["warnings"]), [1, 3])
        self.assertEqual(result["groups"]["guest"]["end_bytes"], 64)

    def test_split(self):
        result = subject.analyze_lifetimes(self.trace("map anon 0x0+0x100", "unmap 0x10+0x20",
                                                     "unmap 0x10+0x20"), start=1)
        self.assertEqual(result["groups"]["guest"]["delta_bytes"], -32)
        self.assertEqual(len(result["live_ranges"]), 2)
        self.assertEqual(result["warnings"][0]["line"], 3)

    def test_overlap(self):
        result = subject.analyze_lifetimes(self.trace("map anon 0x0+0x100", "map file 0x80+0x100",
                                                     "remap fixed 0x0+0x10"))
        self.assertEqual(result["groups"]["guest"]["end_bytes"], 384)
        self.assertEqual(len(result["warnings"]), 1)

    def test_domains(self):
        events = [dict(line=i, domain="gpu", kind="texture", id=str(i), action="create", bytes=4,
                       site="load") for i in range(1, 4)]
        events.append(dict(events[-1], domain="cpu"))
        events.extend([dict(events[-1], action="release", line=4)] * 2)
        result = subject.analyze_lifetimes([], events)
        self.assertTrue(result["groups"]["gpu/texture"]["sustained_growth"])
        self.assertEqual(result["groups"]["cpu/texture"]["end_bytes"], 0)
        self.assertEqual(len(result["warnings"]), 1)
        self.assertEqual(len(subject.analyze_lifetimes([], events, end=2)["outstanding"]), 2)


if __name__ == "__main__":
    unittest.main()
