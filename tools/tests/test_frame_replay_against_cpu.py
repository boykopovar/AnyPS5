import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import frame_replay_against_cpu as against


def entry(name, major, stage="pixel", code="aa", same=1000, minor=0, frame=0):
    return {"pass": name, "kind": "draw", "frame": frame, "programs": [{"stage": stage, "address": 256, "uses": 1, "hash": code, "bytes": 16}],
            "compared": {"same": same, "rounding": 0, "minor": minor, "major": major, "higher": 0.25, "pages": {"8_8_8_8_unorm": 2}}}


class AgainstCpuTests(unittest.TestCase):
    def test_nothing_differs(self):
        text = against.render([entry("0.0.1", 0), entry("0.0.2", 5)], 0.01, 10)
        self.assertEqual(text, "2 passes compared with the CPU driver, 0 differ in at least 1.0% of their words")

    def test_a_limit_of_zero_leaves_out_equal_passes(self):
        text = against.render([entry("0.0.1", 0), entry("0.0.2", 0, same=0), entry("0.0.3", 1)], 0.0, 10).splitlines()
        self.assertTrue(text[0].endswith(", 1 differ in at least 0.0% of their words"), text[0])
        self.assertTrue(text[1].startswith("First: 0.0.3 "), text[1])

    def test_first_and_worst(self):
        text = against.render([entry("0.0.1", 0), entry("0.0.2", 200, code="bb"), entry("0.0.3", 1000, code="cc")], 0.01, 10).splitlines()
        self.assertTrue(text[1].startswith("First: 0.0.2 (draw, frame 0): 16.7% of 1200 words far apart"), text[1])
        self.assertTrue(text[3].startswith("  0.0.3 "), text[3])

    def test_a_shader_wrong_every_time_leads(self):
        passes = [entry(str(index), 500, code="often") for index in range(3)] + [entry(str(index + 3), 0, code="often") for index in range(3)]
        passes.append(entry("9", 100, code="always"))
        self.assertEqual([(name, wrong, used) for (_, name), wrong, used, _ in against.suspects(passes, 0.01)], [("always", 1, 1), ("often", 3, 6)])

    def test_a_pass_without_shaders(self):
        copy = {"pass": "0.0.1", "kind": "copy", "frame": 1, "compared": {"same": 0, "rounding": 0, "minor": 0, "major": 4, "higher": 0.0, "pages": {"exact": 1}}}
        self.assertIn("no shader", against.render([copy], 0.01, 10))

    def test_reads_only_compared_entries(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "passes.jsonl"
            path.write_text("\n".join(json.dumps(item) for item in ({"kind": "start"}, entry("0.0.1", 1), {"kind": "end"})) + "\n", encoding="utf-8")
            self.assertEqual([item["pass"] for item in against.read_passes(path)], ["0.0.1"])
            path.write_text(json.dumps({"pass": "0.0.1", "compared": {"same": 1}}), encoding="utf-8")
            with self.assertRaises(ValueError):
                against.read_passes(path)

    def test_a_failed_start_ends_the_other_replay(self):
        started = []

        def start(*_):
            if started:
                raise OSError("no such file")
            started.append(subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)"]))
            self.addCleanup(started[0].wait)
            self.addCleanup(started[0].kill)
            return started[0]

        with tempfile.TemporaryDirectory() as directory, mock.patch.object(against, "start", start):
            with self.assertRaises(OSError):
                against.compare(Path("replay"), Path("capture"), Path("driver"), Path(directory))
        self.assertIsNotNone(started[0].poll())

    def test_finds_the_cpu_driver(self):
        with tempfile.TemporaryDirectory() as directory:
            with self.assertRaises(ValueError):
                against.find_cpu_driver([directory])
            wanted = Path(directory) / "lvp_icd.x86_64.json"
            wanted.write_text("{}", encoding="utf-8")
            self.assertEqual(against.find_cpu_driver([directory]), wanted)


if __name__ == "__main__":
    unittest.main()
