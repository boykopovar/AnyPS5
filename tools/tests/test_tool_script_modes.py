import os
import shutil
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def tracked_modes():
    result = subprocess.run(["git", "ls-files", "-s", "-z", "--", "tools/*.py"], cwd=ROOT, capture_output=True)
    if result.returncode != 0:
        raise unittest.SkipTest("not a Git checkout")
    return parse_index_modes(result.stdout)


def parse_index_modes(output):
    modes = {}
    for record in output.split(b"\0"):
        if not record:
            continue
        meta, separator, path = record.partition(b"\t")
        if not separator:
            raise ValueError("Git index record is missing its path separator")
        modes[os.fsdecode(path)] = meta.split()[0].decode("ascii")
    return modes


def script_mode_problems(modes, root=ROOT):
    problems = []
    for path, mode in sorted(modes.items()):
        with (root / path).open("rb") as handle:
            if handle.read(2) == b"#!" and mode != "100755":
                problems.append(f"{path} has a shebang but mode {mode}")
    return problems


class ToolScriptModeTests(unittest.TestCase):
    @unittest.skipIf(shutil.which("git") is None, "git is not installed")
    def test_a_tool_with_a_shebang_is_executable(self):
        self.assertEqual(script_mode_problems(tracked_modes()), [])


if __name__ == "__main__":
    unittest.main()
