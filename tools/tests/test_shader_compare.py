from pathlib import Path
from unittest.mock import patch
import contextlib
import io
import json
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import shader_compare

FAKE_REPLAY = r"""
import os
import sys
import time
from pathlib import Path

side = sys.argv[1]
assert os.environ["ANYPS5_NO_SHADER_CACHE"] == "1"
failed = 0
for name in (argument for argument in sys.argv[2:] if not argument.startswith("--")):
    kind, number = Path(name).read_text().split()
    if kind == "unreadable":
        print(f"{name}: could not load request: no request")
        failed = 1
        continue
    print(f"{name}: 4 code words", flush=True)
    if kind == "crash" and side == "candidate":
        os._exit(70)
    if kind == "later" and side == "candidate":
        seen = Path(__file__).with_name("seen")
        if seen.exists():
            os._exit(70)
        seen.touch()
    if kind == "hang" and side == "candidate":
        time.sleep(60)
    if kind == "slow" and side == "candidate":
        time.sleep(1)
    if kind == "reworded":
        print(f"  recompile failed: {side} refuses opcode {number}")
        failed = 1
        continue
    refused = {"refused": True, "drops": side == "candidate", "fixed": side == "baseline", "prepare": "--prepare" not in sys.argv}
    if refused.get(kind):
        print("  prepare failed with speculation, preparing again without it")
        print(f"  recompile failed: unsupported opcode {number}\n  attached context")
        failed = 1
        continue
    module = [0x07230203, 0x10400, 0, 8, 0, 2 << 16 | 17, 1]
    if side == "candidate" and kind == "grows":
        module += [1 << 16 | 1, 1 << 16 | 1]
    if side == "candidate" and kind == "operand":
        module[-1] = 2
    if side == "candidate" and kind == "opcode":
        module[-2] += 1
    module[2] = int.from_bytes(os.urandom(4), "little") if kind == "random" else int(number)
    print(f"  recompiled: {len(module)} SPIR-V words")
    if kind == "unwritten" and side == "candidate":
        Path(name + ".spv").touch()
        print(f"  could not write {name}.spv")
        failed = 1
        continue
    if "--spv" in sys.argv:
        Path(name + ".spv").write_bytes(b"".join(word.to_bytes(4, sys.byteorder) for word in module))
sys.exit(failed)
"""


class ShaderCompareTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.dumps = self.root / "dumps"
        script = self.root / "replay.py"
        script.write_text(FAKE_REPLAY, encoding="utf-8")
        replacement = patch.object(shader_compare, "replay_program", lambda build: [sys.executable, str(script), build.name])
        replacement.start()
        self.addCleanup(replacement.stop)

    def request(self, kind, number=0, name=None):
        path = self.dumps / (name or f"{kind}_{number}.req")
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(f"{kind} {number}", encoding="utf-8")

    def run_tool(self, *options):
        output = io.StringIO()
        file = self.root / "results.json"
        file.unlink(missing_ok=True)
        arguments = [str(self.dumps), "--baseline", "baseline", "--candidate", "candidate", "--jobs", "2", "--json", str(file), *options]
        with contextlib.redirect_stdout(output), contextlib.redirect_stderr(output):
            try:
                code = shader_compare.main(arguments)
            except SystemExit as stop:
                code = stop.code
        self.written = json.loads(file.read_text(encoding="utf-8")) if file.exists() else {"requests": []}
        return code, output.getvalue(), {Path(result["request"]).name: result["status"] for result in self.written["requests"]}

    def test_each_kind_of_difference(self):
        for kind in ("same", "operand", "opcode", "grows", "fixed", "refused", "unreadable", "reworded"):
            self.request(kind)
        code, output, statuses = self.run_tool()
        self.assertEqual(code, 0, output)
        self.assertEqual(statuses, {
            "same_0.req": "identical", "operand_0.req": "changed, same operations", "opcode_0.req": "changed, other operations",
            "grows_0.req": "changed, other operations", "fixed_0.req": "newly translating", "refused_0.req": "failing in both, same message", "unreadable_0.req": "failing in both, same message",
            "reworded_0.req": "failing in both, other message"})
        self.assertIn("Changed modules: 21 -> 23 SPIR-V words, 1 larger, 0 smaller", output)
        self.assertIn("+2 words (7 -> 9)", output)
        self.assertIn("1: no request", output)
        self.assertIn("1: baseline refuses opcode 0 -> candidate refuses opcode 0", output)

    def test_a_request_that_newly_fails_gives_exit_code_one(self):
        for number in range(3):
            self.request("drops", number)
            self.request("refused", number)
        self.request("same")
        code, output, _ = self.run_tool()
        self.assertEqual(code, 1)
        self.assertIn("Newly failing, by message:\n  3: unsupported opcode 0\n", output)
        self.assertEqual((output.count("drops_"), output.count("refused_")), (3, 1))

    def test_a_crash_and_a_hang_cost_only_their_own_request(self):
        for number in range(3):
            self.request("same", number)
        self.request("crash")
        self.request("hang")
        code, output, statuses = self.run_tool("--timeout", "3")
        self.assertEqual(code, 1)
        self.assertEqual(sorted(statuses.values()), ["identical"] * 3 + ["newly failing"] * 2)
        self.assertIn("the replay crashed with exit code 70", output)
        self.assertIn("no result within 3 s", output)

    def test_a_failure_in_a_later_run_is_reported(self):
        self.request("later")
        self.request("same")
        code, output, statuses = self.run_tool("--runs", "2", "--jobs", "1")
        self.assertEqual(code, 1, output)
        self.assertEqual(statuses, {"later_0.req": "newly failing", "same_0.req": "identical"})

    def test_a_module_that_was_not_written_is_no_result(self):
        self.request("same")
        self.request("unwritten")
        code, output, _ = self.run_tool()
        self.assertEqual(code, 2, output)
        self.assertIn("the replay of candidate could not write 1.req.spv", output)

    def test_expect_identical_refuses_every_difference(self):
        self.request("same")
        self.request("refused")
        self.assertEqual(self.run_tool("--expect-identical")[0], 0)
        self.request("operand")
        self.assertEqual(self.run_tool()[0], 0)
        self.assertEqual(self.run_tool("--expect-identical")[0], 1)

    def test_a_comparison_that_says_nothing_gives_exit_code_two(self):
        self.dumps.mkdir()
        code, output, _ = self.run_tool()
        self.assertEqual(code, 2)
        self.assertIn("no .req file found", output)
        self.request("refused")
        code, output, _ = self.run_tool()
        self.assertEqual(code, 2)
        self.assertIn("translates none of 1 requests: unsupported opcode 0", output)
        self.request("random")
        code, output, _ = self.run_tool()
        self.assertEqual(code, 2)
        self.assertIn("differs from itself", output)

    def test_equal_files_count_once_and_equal_names_do_not_collide(self):
        self.request("same", 1, "first/shader_1.req")
        self.request("same", 1, "second/shader_1.req")
        self.request("same", 2, "third/shader_1.req")
        code, output, _ = self.run_tool()
        self.assertEqual(code, 0)
        self.assertIn("2 requests", output)
        self.assertIn("identical: 2", output)

    def test_equal_files_that_are_replayed_in_another_way_both_count(self):
        self.request("prepare", 0, "shader_1.prepare.req")
        self.request("prepare", 0, "shader_1.req")
        self.assertEqual(self.run_tool()[2], {"shader_1.prepare.req": "identical", "shader_1.req": "failing in both, same message"})

    def test_each_folder_has_its_own_line(self):
        self.request("same", 1, "first/shader_1.req")
        self.request("same", 2, "first/later/shader_2.req")
        self.request("same", 1, "second/shader_1.req")
        self.request("drops", 3, "second/shader_3.req")
        code, output, _ = self.run_tool()
        self.assertEqual(code, 1)
        self.assertIn("3 requests in", output)
        self.assertIn("By folder:\n  first: 2 requests; identical: 2\n  second: 2 requests; identical: 1; newly failing: 1\n", output)
        results = shader_compare.find_requests([self.dumps / "first", self.dumps / "second"])
        self.assertEqual(list(results.values()), [[str(self.dumps / "first")], [str(self.dumps / "first"), str(self.dumps / "second")], [str(self.dumps / "second")]])

    def test_one_folder_has_no_table(self):
        self.request("same")
        self.assertNotIn("By folder", self.run_tool()[1])

    def test_the_time_of_each_build_is_reported(self):
        self.request("slow")
        _, output, statuses = self.run_tool("--runs", "2")
        self.assertEqual(statuses, {"slow_0.req": "identical"})
        self.assertRegex(output, r"sum of each batch's fastest of 2: [\d.]+ s -> [\d.]+ s \(\+[\d.]+ %\)")
        baseline, candidate = self.written["seconds"]
        self.assertGreater(candidate - baseline, 0.5)

    def test_a_batch_that_was_stopped_has_no_time(self):
        self.request("same")
        self.request("crash")
        output = self.run_tool()[1]
        self.assertNotIn("Replay time", output)

    def test_the_time_names_the_requests_it_covers(self):
        for number in range(shader_compare.BATCH_REQUESTS):
            self.request("same", number)
        self.assertRegex(self.run_tool()[1], r"Replay time, sum")
        self.request("crash", 0, "z.req")
        self.assertRegex(self.run_tool()[1], r"Replay time of 64 of the 65 requests, sum")
        self.assertEqual(self.written["timed_requests"], 64)

    def test_every_batch_is_compared_and_named(self):
        count = shader_compare.BATCH_REQUESTS + 6
        for number in range(count):
            self.request("grows" if number == count - 1 else "same", number, f"{number:03}.req")
        _, _, statuses = self.run_tool()
        self.assertEqual(len(statuses), count)
        self.assertEqual([name for name, status in statuses.items() if status != "identical"], [f"{count - 1:03}.req"])
        self.assertEqual(len(self.run_tool("--every", "2")[2]), count // 2)

    def test_requests_saved_before_a_capture_are_only_prepared(self):
        self.request("prepare", 0, "shader_1.prepare.req")
        self.request("same")
        self.assertEqual(self.run_tool()[2], {"shader_1.prepare.req": "identical", "same_0.req": "identical"})


class ModuleTests(unittest.TestCase):
    def test_operations_refuse_an_instruction_without_a_length(self):
        with self.assertRaises(ValueError):
            shader_compare.operations(struct.pack("6I", 0x07230203, 0, 0, 0, 0, 1))

    def test_a_missing_replay_names_its_target(self):
        with tempfile.TemporaryDirectory() as folder, self.assertRaisesRegex(ValueError, "build the target agc_shader_replay"):
            shader_compare.replay_program(Path(folder))

    def test_a_replay_can_be_named_itself(self):
        with tempfile.TemporaryDirectory() as folder:
            program = Path(folder, "Release", "agc_shader_replay.exe")
            program.parent.mkdir()
            program.touch()
            self.assertEqual(shader_compare.replay_program(program), [str(program.resolve())])


if __name__ == "__main__":
    unittest.main()
