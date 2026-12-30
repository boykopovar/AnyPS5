import re
import unittest
from pathlib import Path

WORKFLOWS = Path(__file__).resolve().parents[2] / ".github/workflows"
FILES = ("emscripten-libraries.yml", "windows-msys2.yml")
CTEST = re.compile(r"^\s*(?:run:\s*)?ctest\s")
STEP = re.compile(r"^\s+-\s")
WORKING_DIRECTORY = re.compile(r"^\s+working-directory:\s*(\S+)")


def ctest_invocations(workflow):
    calls = []
    working_directory = None
    for line in workflow.splitlines():
        if STEP.match(line):
            working_directory = None
        directory = WORKING_DIRECTORY.match(line)
        if directory:
            working_directory = directory.group(1)
        if CTEST.match(line):
            calls.append((line.strip(), working_directory))
    return calls


def findings(workflows):
    calls = {name: ctest_invocations(workflows[name]) for name in FILES}
    problems = []
    emscripten = calls["emscripten-libraries.yml"]
    windows = calls["windows-msys2.yml"]
    if len(emscripten) != 2 or len(windows) != 1:
        problems.append("expected two Emscripten and one Windows CTest steps")
    for name, entries in calls.items():
        for command, _ in entries:
            if "--no-tests=error" not in command:
                problems.append(f"{name} CTest command is missing --no-tests=error")
    expected_dirs = ("build-native", "build-portable")
    actual_dirs = tuple(re.search(r"--test-dir\s+(\S+)", command).group(1)
                        if re.search(r"--test-dir\s+(\S+)", command) else None
                        for command, _ in emscripten)
    if actual_dirs != expected_dirs:
        problems.append("Emscripten CTest steps must use build-native and build-portable respectively")
    if len(windows) == 1 and windows[0][1] != "build":
        problems.append("Windows CTest step must keep working-directory: build")
    return problems


class CtestNoTestsFlagTests(unittest.TestCase):
    def test_every_direct_ctest_call_fails_on_zero_tests(self):
        workflows = {name: (WORKFLOWS / name).read_text(encoding="utf-8") for name in FILES}
        self.assertEqual(findings(workflows), [])

    def test_native_test_directory_cannot_satisfy_portable_step(self):
        workflows = {name: (WORKFLOWS / name).read_text(encoding="utf-8") for name in FILES}
        name = "emscripten-libraries.yml"
        workflows[name] = workflows[name].replace("ctest --test-dir build-portable", "ctest --test-dir build-native", 1)
        self.assertIn("Emscripten CTest steps must use build-native and build-portable respectively",
                      findings(workflows))

    def test_shell_comment_does_not_satisfy_ctest_flag_check(self):
        workflows = {name: (WORKFLOWS / name).read_text(encoding="utf-8") for name in FILES}
        name = "windows-msys2.yml"
        workflows[name] = workflows[name].replace(" --no-tests=error", "", 1)
        workflows[name] += "\n# ctest --no-tests=error\n"
        self.assertIn(f"{name} CTest command is missing --no-tests=error", findings(workflows))


if __name__ == "__main__":
    unittest.main()
