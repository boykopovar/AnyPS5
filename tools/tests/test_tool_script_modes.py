import os
import shutil
import subprocess
import tempfile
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

    def test_index_records_preserve_unusual_paths_and_report_non_executable_scripts(self):
        unicode_path = "tools/caf\N{LATIN SMALL LETTER E WITH ACUTE}.py"
        unusual_path = "tools/with\ttab\nand newline.py"
        records = b"".join(
            b"100644 " + b"0" * 40 + b" 0\t" + os.fsencode(path) + b"\0"
            for path in (unicode_path, unusual_path)
        )
        modes = parse_index_modes(records)
        self.assertEqual(modes, {unicode_path: "100644", unusual_path: "100644"})

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            script = root / unicode_path
            script.parent.mkdir()
            script.write_bytes(b"#!/usr/bin/env python3\n")
            self.assertEqual(script_mode_problems({unicode_path: "100644"}, root),
                             [f"{unicode_path} has a shebang but mode 100644"])


if __name__ == "__main__":
    unittest.main()
