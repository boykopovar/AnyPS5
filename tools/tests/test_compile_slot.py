import os
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[1] / "compile_slot.sh"
BASH = shutil.which("bash")


def run(path, slot_dir, command, slots="1"):
    env = {"PATH": path, "ANYPS5_COMPILE_SLOT_DIR": str(slot_dir), "ANYPS5_COMPILE_SLOTS": slots}
    try:
        return subprocess.run([BASH, str(SCRIPT), *command], env=env, capture_output=True, text=True, timeout=10)
    except subprocess.TimeoutExpired:
        raise AssertionError("compile_slot.sh did not exit within 10 seconds")


def launch(slot_dir, slots, command):
    env = os.environ.copy()
    env["ANYPS5_COMPILE_SLOT_DIR"] = str(slot_dir)
    env["ANYPS5_COMPILE_SLOTS"] = str(slots)
    return subprocess.Popen([BASH, str(SCRIPT), *command], env=env, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, text=True)


def wait_for_file(path, process):
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline:
        if path.exists():
            return
        if process.poll() is not None:
            raise AssertionError(f"compile wrapper exited before creating {path}")
        time.sleep(0.02)
    raise AssertionError(f"timed out waiting for {path}")


@unittest.skipUnless(BASH and sys.platform.startswith("linux"), "needs bash on Linux")
class CompileSlotTests(unittest.TestCase):
    def test_exits_when_flock_is_missing(self):
        with tempfile.TemporaryDirectory() as tmp:
            bin_dir = Path(tmp) / "bin"
            bin_dir.mkdir()
            (bin_dir / "sleep").symlink_to(shutil.which("sleep"))
            result = run(str(bin_dir), Path(tmp), ["true"])
        self.assertEqual(result.returncode, 2)
        self.assertIn("flock is required", result.stderr)

    def test_lock_error_stops_the_compiler_wrapper(self):
        with tempfile.TemporaryDirectory() as tmp:
            flock = Path(tmp) / "flock"
            flock.write_text("#!/bin/sh\nexit 71\n")
            flock.chmod(0o755)
            result = run(os.pathsep.join((tmp, os.environ["PATH"])), Path(tmp), ["true"])
        self.assertEqual(result.returncode, 71)
        self.assertIn("flock failed", result.stderr)

    @unittest.skipUnless(shutil.which("flock"), "needs flock")
    def test_exits_when_the_slot_cannot_be_created(self):
        with tempfile.TemporaryDirectory() as tmp:
            result = run(os.environ["PATH"], Path(tmp) / "missing", ["true"])
        self.assertEqual(result.returncode, 2)
        self.assertIn("cannot create", result.stderr)

    @unittest.skipUnless(shutil.which("flock"), "needs flock")
    def test_runs_the_command_when_a_slot_is_free(self):
        with tempfile.TemporaryDirectory() as tmp:
            result = run(os.environ["PATH"], Path(tmp), [sys.executable, "-c", "print('compiled')"])
        self.assertEqual((result.returncode, result.stdout.strip()), (0, "compiled"))

    @unittest.skipUnless(shutil.which("flock"), "needs flock")
    def test_one_slot_serializes_commands_and_propagates_first_exit(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            slot_dir = root / "slots"
            slot_dir.mkdir()
            first_started = root / "first-started"
            second_started = root / "second-started"
            release = root / "release"
            first = launch(slot_dir, 1, [BASH, "-c", 'touch "$1"; while [ ! -e "$2" ]; do sleep 0.02; done; exit 23',
                                         "child", str(first_started), str(release)])
            second = None
            try:
                wait_for_file(first_started, first)
                second = launch(slot_dir, 1, [BASH, "-c", 'touch "$1"', "child", str(second_started)])
                time.sleep(0.25)
                self.assertFalse(second_started.exists())
                release.touch()
                first_out, first_err = first.communicate(timeout=5)
                second_out, second_err = second.communicate(timeout=5)
                self.assertEqual((first.returncode, first_out, first_err), (23, "", ""))
                self.assertEqual((second.returncode, second_out, second_err), (0, "", ""))
                self.assertTrue(second_started.exists())
            finally:
                release.touch()
                for process in (first, second):
                    if process is not None and process.poll() is None:
                        process.kill()
                        process.communicate()

    @unittest.skipUnless(shutil.which("flock"), "needs flock")
    def test_two_slots_allow_competing_commands_to_start(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            slot_dir = root / "slots"
            slot_dir.mkdir()
            release = root / "release"
            started = [root / "first-started", root / "second-started"]
            processes = [launch(slot_dir, 2, [BASH, "-c",
                                               'touch "$1"; while [ ! -e "$2" ]; do sleep 0.02; done',
                                               "child", str(marker), str(release)]) for marker in started]
            try:
                for marker, process in zip(started, processes):
                    wait_for_file(marker, process)
                release.touch()
                for process in processes:
                    self.assertEqual(process.communicate(timeout=5), ("", ""))
                    self.assertEqual(process.returncode, 0)
            finally:
                release.touch()
                for process in processes:
                    if process.poll() is None:
                        process.kill()
                        process.communicate()

    @unittest.skipUnless(shutil.which("flock"), "needs flock")
    def test_invalid_slot_counts_exit_before_waiting(self):
        for slots in ("0", "-1", "invalid"):
            with self.subTest(slots=slots), tempfile.TemporaryDirectory() as tmp:
                result = run(os.environ["PATH"], Path(tmp), ["true"], slots=slots)
            self.assertEqual(result.returncode, 2)
            self.assertIn("ANYPS5_COMPILE_SLOTS must be a positive decimal integer", result.stderr)

    @unittest.skipUnless(shutil.which("flock"), "needs flock")
    def test_empty_command_exits_instead_of_waiting(self):
        with tempfile.TemporaryDirectory() as tmp:
            result = run(os.environ["PATH"], Path(tmp), [])
        self.assertEqual(result.returncode, 2)
        self.assertIn("a command is required", result.stderr)


if __name__ == "__main__":
    unittest.main()
