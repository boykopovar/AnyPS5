import io
import json
import subprocess
import sys
import tempfile
import threading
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

    def test_names_no_address_of_the_title(self):
        unknown = [entry("0.0.1", 1000), entry("0.0.2", 0), entry("0.0.3", 1000)]
        for item, address in zip(unknown, (256, 512, 256)):
            del item["programs"][0]["hash"]
            item["programs"][0]["address"] = address
        against.number_unhashed(unknown)
        text = against.render(unknown, 0.01, 10)
        self.assertIn("  pixel 1 without a hash: 2 of 2, ", text)
        for address in ("256", "0x100", "512", "0x200"):
            self.assertNotIn(address, text)

    def test_reads_only_compared_entries(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "passes.jsonl"
            path.write_text("\n".join(json.dumps(item) for item in ({"kind": "start"}, entry("0.0.1", 1), {"kind": "end"})) + "\n", encoding="utf-8")
            self.assertEqual([item["pass"] for item in against.read_passes(path)], ["0.0.1"])
            unhashed = entry("0.0.2", 1)
            del unhashed["programs"][0]["hash"]
            path.write_text(json.dumps(unhashed), encoding="utf-8")
            self.assertEqual(against.read_passes(path)[0]["programs"][0]["hash"], "1 without a hash")
            path.write_text(json.dumps({"pass": "0.0.1", "compared": {"same": 1}}), encoding="utf-8")
            with self.assertRaises(ValueError):
                against.read_passes(path)

    def compare_with(self, directory, card, cpu):
        scripts = {"card": card, "cpu": cpu}
        started = {}

        def start(replay, capture, target, *_):
            with open(target.with_suffix(".log"), "wb") as log:
                started[target.name] = subprocess.Popen([sys.executable, "-c", scripts[target.name]], stdout=log)
            self.addCleanup(started[target.name].wait)
            self.addCleanup(started[target.name].kill)
            return started[target.name]

        with mock.patch.object(against, "start", start):
            try:
                return against.compare(Path("replay"), Path("capture"), [Path("driver")], Path(directory))
            finally:
                self.assertTrue(all(replay.poll() is not None for replay in started.values()))

    def test_a_failed_replay_ends_the_other_one(self):
        with tempfile.TemporaryDirectory() as directory, self.assertRaises(RuntimeError) as raised:
            self.compare_with(directory, "import time; time.sleep(60)", "print('lost'); raise SystemExit(3)")
        self.assertIn("cpu (exit 3): lost", str(raised.exception))
        self.assertNotIn("card", str(raised.exception))

    def test_names_both_devices(self):
        selected = "print('[VulkanDevice.cpp:1 VulkanDevice] Selected GPU name={} vendor=0x1 device=0x2')"
        with tempfile.TemporaryDirectory() as directory:
            (Path(directory) / "card").mkdir()
            (Path(directory) / "card" / "passes.jsonl").write_text(json.dumps(entry("0.0.1", 1)), encoding="utf-8")
            devices, passes = self.compare_with(directory, selected.format("a card (x)"), selected.format("llvmpipe"))
            self.assertEqual(devices, {"card": "a card (x)", "cpu": "llvmpipe"})
            self.assertEqual(len(passes), 1)
            with self.assertRaisesRegex(ValueError, "both replays ran on llvmpipe"):
                self.compare_with(directory, selected.format("llvmpipe"), selected.format("llvmpipe"))
            with self.assertRaisesRegex(ValueError, "does not name the device"):
                self.compare_with(directory, "pass", selected.format("llvmpipe"))

    def test_only_the_card_keeps_the_driver_and_device_choice(self):
        seen = {}

        def start(replay, capture, target, option, descriptor, environment):
            seen[target.name] = environment
            if len(seen) == 2:
                raise OSError("not started")

        choice = {"ANYPS5_GPU": "a card", "ANYPS5_GPU_INDEX": "1", "VK_DRIVER_FILES": "card.json", "VK_ADD_DRIVER_FILES": "more.json"}
        with mock.patch.dict(against.os.environ, choice), mock.patch.object(against, "start", start), mock.patch.object(against, "stop"), tempfile.TemporaryDirectory() as directory:
            with self.assertRaises(OSError):
                against.compare(Path("replay"), Path("capture"), [Path("a.json"), Path("b.json")], Path(directory))
        self.assertEqual({name: seen["card"][name] for name in choice}, choice)
        self.assertFalse({"ANYPS5_GPU", "ANYPS5_GPU_INDEX", "VK_ADD_DRIVER_FILES"} & seen["cpu"].keys())
        self.assertEqual(seen["cpu"]["VK_DRIVER_FILES"], against.os.pathsep.join(("a.json", "b.json")))

    @unittest.skipUnless(sys.platform == "win32", "only Windows replays start again in a process of their own")
    def test_stops_a_replay_that_started_again(self):
        relaunch = "import subprocess, sys; child = subprocess.Popen([sys.executable, '-c', 'import time; print(1, flush=True); time.sleep(60)']); child.wait()"
        replay = subprocess.Popen([sys.executable, "-c", relaunch], stdout=subprocess.PIPE)
        replay.stdout.readline()
        against.stop(replay)
        closed = threading.Thread(target=replay.stdout.read, daemon=True)
        closed.start()
        closed.join(10)
        self.assertFalse(closed.is_alive(), "the replay that started again still runs")
        replay.stdout.close()

    def test_keeps_the_records_of_an_earlier_run(self):
        with tempfile.TemporaryDirectory() as directory, mock.patch.object(against, "compare") as compare, mock.patch("sys.stderr"):
            self.assertEqual(against.main(["capture", "--replay", "replay", "--cpu-driver", "driver", "--out", directory]), 2)
            compare.assert_not_called()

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
                against.compare(Path("replay"), Path("capture"), [Path("driver")], Path(directory))
        self.assertIsNotNone(started[0].poll())

    def test_bad_passes_file_names_the_path(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "passes.jsonl"
            for content in (b"{not json", b"\xff\xfe"):
                with self.subTest(content=content):
                    path.write_bytes(content)
                    with self.assertRaises(ValueError) as raised:
                        against.read_passes(path)
                    self.assertIn(str(path), str(raised.exception))

    def test_non_object_comparison_names_the_pass(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "passes.jsonl"
            path.write_text(json.dumps({"pass": 7, "compared": []}) + "\n", encoding="utf-8")
            with self.assertRaises(ValueError) as raised:
                against.read_passes(path)
            message = str(raised.exception)
            self.assertIn(str(path), message)
            self.assertIn("pass 7", message)

    def test_invalid_limits_are_rejected_before_the_replay(self):
        for arguments in (["--least", "nan"], ["--least", "1.5"], ["--least", "-0.1"], ["--top", "0"]):
            with self.subTest(arguments=arguments), mock.patch("sys.stderr", io.StringIO()), \
                    self.assertRaises(SystemExit) as raised:
                against.main(["capture", "--replay", "replay", *arguments])
            self.assertEqual(raised.exception.code, 2)

    def test_finds_the_cpu_driver(self):
        with tempfile.TemporaryDirectory() as directory:
            with self.assertRaises(ValueError):
                against.find_cpu_drivers([directory])
            wanted = [Path(directory) / name for name in ("lvp_icd.i686.json", "lvp_icd.x86_64.json")]
            for path in wanted:
                path.write_text("{}", encoding="utf-8")
            self.assertEqual(against.find_cpu_drivers([directory]), wanted)


if __name__ == "__main__":
    unittest.main()
