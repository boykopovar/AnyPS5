import json
import os
from pathlib import Path
import contextlib
import io
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))


class FeatureTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="tool feature 界 ")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)

    def cli(self, script, *args):
        return subprocess.run([sys.executable, str(Path(__file__).resolve().parents[1] / script), *map(str, args)],
                              capture_output=True, encoding="utf-8", timeout=15)

    def test_pulse_preview_rejects_a_directory_as_the_command_path(self):
        result = self.cli("preview_pad_input.py", self.root, "cross")
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, "")
        self.assertIn("controller command must be a regular file", result.stderr)

    @unittest.skipUnless(os.name == "posix", "requires the POSIX null device")
    def test_pulse_preview_rejects_a_device_as_the_command_path(self):
        result = self.cli("preview_pad_input.py", Path(os.devnull), "cross")
        self.assertEqual(result.returncode, 2)
        self.assertIn("controller command must be a regular file", result.stderr)

    def test_preview_matches_the_existing_command_reader_without_writes(self):
        from pad_input import previous_sequence
        path = self.root / "command"
        original = b"18446744073709550000 16384 300\n"
        path.write_bytes(original)
        result = self.cli("preview_pad_input.py", path, "l1+r1", "--hold-ms", 5000, "--left-stick", 0, 255, "--touch", 1919, 942, 127, 1)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "18446744073709550001 3072 5000 0 255 128 128 touch(1919,942,127,1)\n")
        self.assertEqual(path.read_bytes(), original)
        self.assertEqual(list(self.root.iterdir()), [path])
        captured = self.root / "captured"
        captured.write_text(result.stdout)
        self.assertEqual(previous_sequence(captured), 18446744073709550001)

    def test_preview_wire_line_matches_queued_bytes_and_invalid_axes_preserve_command(self):
        import pad_input
        import preview_pad_input
        path = self.root / "command"
        arguments = [str(path), "l1+r1", "--hold-ms", "250", "--left-stick", "0", "255",
                     "--touch", "1919", "1079", "127", "1"]
        preview_output = io.StringIO()
        queue_output = io.StringIO()
        with mock.patch.object(pad_input.time, "monotonic_ns", return_value=1000):
            with contextlib.redirect_stdout(preview_output):
                self.assertEqual(preview_pad_input.main(arguments), 0)
            self.assertFalse(path.exists())
            with contextlib.redirect_stdout(queue_output):
                self.assertEqual(pad_input.main(arguments), 0)
        self.assertEqual(preview_output.getvalue().encode("utf-8"), path.read_bytes())
        self.assertIn("Queued l1+r1", queue_output.getvalue())

        original = b"2000 16384 300\n"
        path.write_bytes(original)
        errors = io.StringIO()
        with mock.patch.object(pad_input.time, "monotonic_ns", return_value=1000), \
                contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as failure:
            pad_input.main([str(path), "cross", "--left-stick", "256", "0"])
        self.assertEqual(failure.exception.code, 2)
        self.assertIn("stick axes must be between 0 and 255", errors.getvalue())
        self.assertEqual(path.read_bytes(), original)

    def test_explicit_sequence_preview_skips_all_destination_filesystem_checks(self):
        import preview_pad_input
        output = io.StringIO()
        arguments = ["--sequence", "17", "cross", "--left-stick", "0", "255",
                     "--touch", "10", "20", "3", "0"]
        with mock.patch.object(Path, "is_symlink", side_effect=AssertionError("destination inspected")), \
                mock.patch.object(Path, "stat", side_effect=AssertionError("destination inspected")), \
                mock.patch.object(preview_pad_input, "next_sequence", side_effect=AssertionError("sequence read")), \
                contextlib.redirect_stdout(output):
            self.assertEqual(preview_pad_input.main(arguments), 0)
        self.assertEqual(output.getvalue(), "17 16384 300 0 255 128 128 touch(10,20,3,0)\n")
        structured = self.cli("preview_pad_input.py", "--sequence", "17", "release", "--json")
        self.assertEqual(structured.returncode, 0, structured.stderr)
        self.assertEqual(json.loads(structured.stdout), {"sequence": "17", "button_mask": 0, "hold_ms": 300})

    def test_explicit_sequence_rejects_a_destination_and_invalid_sequences(self):
        destination = self.root / "command"
        for arguments in ((destination, "cross", "--sequence", "17"),
                          ("--sequence", "0", "cross"), ("--sequence", "18446744073709551616", "cross")):
            with self.subTest(arguments=arguments):
                result = self.cli("preview_pad_input.py", *arguments)
                self.assertEqual((result.returncode, result.stdout), (2, ""))
                self.assertNotIn("Traceback", result.stderr)
                self.assertFalse(destination.exists())

    def test_json_preview_preserves_large_sequence_and_optional_inputs_without_writes(self):
        path = self.root / "command"
        original = b"18446744073709550000 16384 300\n"
        path.write_bytes(original)
        result = self.cli("preview_pad_input.py", path, "cross", "--hold-ms", 5000,
                          "--left-stick", 0, 255, "--touch", 1919, 942, 127, 1, "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(json.loads(result.stdout), {
            "sequence": "18446744073709550001",
            "button_mask": 16384,
            "hold_ms": 5000,
            "left_stick": [0, 255],
            "right_stick": [128, 128],
            "touch": {"x": 1919, "y": 942, "id": 127, "active": True},
        })
        self.assertEqual(path.read_bytes(), original)

        inactive = self.cli("preview_pad_input.py", path, "release", "--touch", 0, 0, 0, 0, "--json")
        self.assertEqual(inactive.returncode, 0, inactive.stderr)
        value = json.loads(inactive.stdout)
        self.assertEqual(value["touch"], {"x": 0, "y": 0, "id": 0, "active": False})
        self.assertNotIn("left_stick", value)

        omitted = self.cli("preview_pad_input.py", path, "release", "--json")
        self.assertEqual(omitted.returncode, 0, omitted.stderr)
        self.assertNotIn("touch", json.loads(omitted.stdout))
        self.assertNotIn("left_stick", json.loads(omitted.stdout))
        self.assertEqual(path.read_bytes(), original)

    def test_invalid_and_exhausted_inputs_leave_the_destination_unchanged(self):
        path = self.root / "command"
        for extra in (["--hold-ms", "0"], ["--right-stick", "256", "0"], ["--touch", "0", "0", "128", "0"]):
            result = self.cli("preview_pad_input.py", path, "cross", *extra)
            self.assertEqual((result.returncode, result.stdout), (2, ""))
            self.assertFalse(path.exists())
        path.write_text("18446744073709551615 16384 300\n")
        result = self.cli("preview_pad_input.py", path, "cross")
        self.assertEqual((result.returncode, result.stdout), (2, ""))

    def test_preview_rejects_an_unavailable_command_parent_without_writes(self):
        non_directory = self.root / "file"
        non_directory.write_bytes(b"keep")
        for parent in (self.root / "missing", non_directory):
            with self.subTest(parent=parent):
                result = self.cli("preview_pad_input.py", parent / "command", "cross")
                self.assertEqual((result.returncode, result.stdout), (2, ""))
                self.assertIn(f"directory does not exist: {parent}", result.stderr)
                self.assertNotIn("Traceback", result.stderr)
                self.assertEqual(list(self.root.iterdir()), [non_directory])
                self.assertEqual(non_directory.read_bytes(), b"keep")

    def test_preview_rejects_dangling_command_link_with_missing_target_parent(self):
        link = self.root / "command"
        target = self.root / "missing" / "command"
        import contextlib
        import io
        from unittest.mock import patch
        import preview_pad_input

        stdout, stderr = io.StringIO(), io.StringIO()
        with patch.object(Path, "is_symlink", lambda p: p == link), \
                patch.object(Path, "resolve", return_value=target), \
                contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr), \
                self.assertRaises(SystemExit) as error:
            preview_pad_input.main([str(link), "cross"])
        self.assertEqual((error.exception.code, stdout.getvalue()), (2, ""))
        self.assertIn(f"directory does not exist: {target.parent}", stderr.getvalue())
        self.assertFalse(target.parent.exists())

    def test_preview_accepts_the_full_touch_height_that_pad_input_queues(self):
        from pad_input import previous_sequence
        path = self.root / "command"
        for y in (943, 1079):
            with self.subTest(y=y):
                result = self.cli("preview_pad_input.py", path, "release", "--touch", 1919, y, 127, 1)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertTrue(result.stdout.endswith(f" 0 300 touch(1919,{y},127,1)\n"), result.stdout)
                self.assertFalse(path.exists())
                captured = self.root / "captured"
                captured.write_text(result.stdout)
                self.assertEqual(previous_sequence(captured), int(result.stdout.split()[0]))
        result = self.cli("preview_pad_input.py", path, "release", "--touch", 0, 1080, 0, 1)
        self.assertEqual((result.returncode, result.stdout), (2, ""))
        self.assertFalse(path.exists())

    def test_closed_output_pipe_is_quiet_for_text_and_json_previews(self):
        path = self.root / "command"
        for options in ([], ["--json"]):
            with self.subTest(options=options):
                read_fd, write_fd = os.pipe()
                os.close(read_fd)
                try:
                    result = subprocess.run([sys.executable,
                                             str(Path(__file__).resolve().parents[1] / "preview_pad_input.py"),
                                             str(path), "cross", *options],
                                            stdout=write_fd, stderr=subprocess.PIPE, timeout=15)
                finally:
                    os.close(write_fd)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stderr, b"")
                self.assertFalse(path.exists())


if __name__ == "__main__":
    unittest.main()
