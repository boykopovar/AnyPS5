import contextlib
import ctypes
import copy
import errno
import io
import json
import os
import stat
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pad_input
import pad_timeline


class TimelineTests(unittest.TestCase):
    def setUp(self):
        self.document = {"version": 1, "events": [
            {"at_ms": 200, "hold_ms": 100, "buttons": ["cross", "r1"]},
            {"at_ms": 500, "hold_ms": 200, "buttons": ["down"]},
        ]}

    def test_compilation_and_repetition(self):
        text = pad_timeline.compile_timeline(self.document, 42, 2, 300)
        self.assertEqual(text, "APS5_PAD_TIMELINE 1 42 4\n200 100 18432\n500 200 64\n1200 100 18432\n1500 200 64\n")

    def test_start_delay_offsets_every_repetition_without_changing_the_period(self):
        document = {"version": 1, "events": [
            {"at_ms": 10, "hold_ms": 25, "buttons": ["cross"]},
            {"at_ms": 50, "hold_ms": 10, "buttons": ["release"]},
        ]}
        self.assertEqual(pad_timeline.compile_timeline(document, 42, 2, 20, 500),
                         "APS5_PAD_TIMELINE 1 42 4\n510 25 16384\n550 10 0\n590 25 16384\n630 10 0\n")

    def test_touchpad_half_names_keep_their_command_bits(self):
        self.document["events"][0]["buttons"] = ["cross", "touch-left", "touch-right"]
        self.assertIn("200 100 6307840", pad_timeline.compile_timeline(self.document, 1))

    def test_sticks_are_written_after_the_buttons(self):
        self.document["events"][0]["left_stick"] = [255, 0]
        self.document["events"][1]["right_stick"] = [10, 245]
        text = pad_timeline.compile_timeline(self.document, 7)
        self.assertEqual(text, "APS5_PAD_TIMELINE 1 7 2\n200 100 18432 255 0 128 128\n500 200 64 128 128 10 245\n")

    def test_stick_positions_are_validated(self):
        for position in [None, [], [128], [128, 128, 128], [256, 128], [-1, 128], [True, 128], [128.0, 128], "128,128"]:
            with self.subTest(position=position):
                self.document["events"][0]["left_stick"] = position
                with self.assertRaises(ValueError):
                    pad_timeline.compile_timeline(self.document, 1)

    def test_unknown_event_fields_are_rejected(self):
        self.document["events"][0]["stick"] = [128, 128]
        with self.assertRaises(ValueError):
            pad_timeline.compile_timeline(self.document, 1)

    def test_empty_buttons_release(self):
        self.document["events"][0]["buttons"] = []
        self.assertIn("200 100 0", pad_timeline.compile_timeline(self.document, 1))

    def test_release_cannot_be_combined(self):
        self.document["events"][0]["buttons"] = ["release", "cross"]
        with self.assertRaises(ValueError):
            pad_timeline.compile_timeline(self.document, 1)

    def test_duplicate_buttons_are_rejected(self):
        document = {
            "version": 1,
            "events": [
                {"at_ms": 0, "hold_ms": 100, "buttons": ["cross", "cross"]}
            ],
        }

        for buttons in (
            ["cross", "cross"],
            ["l1", "r1", "l1"],
            ["release", "release"],
        ):
            with self.subTest(buttons=buttons):
                document["events"][0]["buttons"] = buttons
                with self.assertRaisesRegex(ValueError, "duplicate button names"):
                    pad_timeline.compile_timeline(document, sequence=1)

    def test_unknown_buttons(self):
        for buttons in [["typo"], "cross", [True]]:
            with self.subTest(buttons=buttons):
                self.document["events"][0]["buttons"] = buttons
                with self.assertRaises(ValueError):
                    pad_timeline.compile_timeline(self.document, 1)

    def test_overlaps(self):
        self.document["events"][1]["at_ms"] = 250
        with self.assertRaises(ValueError):
            pad_timeline.compile_timeline(self.document, 1)

    def test_adjacent_events_and_exact_one_hour_end_are_valid(self):
        adjacent = {"version": 1, "events": [
            {"at_ms": 0, "hold_ms": 100, "buttons": ["cross"]},
            {"at_ms": 100, "hold_ms": 10, "buttons": ["release"]},
        ]}
        self.assertIn("100 10 0", pad_timeline.compile_timeline(adjacent, 1))
        at_limit = {"version": 1, "events": [{"at_ms": 3599999, "hold_ms": 1, "buttons": ["cross"]}]}
        self.assertIn("3599999 1", pad_timeline.compile_timeline(at_limit, 1))

    def test_out_of_order_nonoverlapping_event_is_rejected_without_negative_conflict(self):
        document = {"version": 1, "events": [
            {"at_ms": 10, "hold_ms": 10, "buttons": ["cross"]},
            {"at_ms": 0, "hold_ms": 1, "buttons": ["release"]},
        ]}
        with self.assertRaisesRegex(ValueError, r"events\[1\].*starts before events\[0\]"):
            pad_timeline.compile_timeline(document, 1)

    def test_cli_distinguishes_event_overlap_from_one_hour_overrun(self):
        cases = (
            ({"version": 1, "events": [
                {"at_ms": 0, "hold_ms": 100, "buttons": ["cross"]},
                {"at_ms": 95, "hold_ms": 10, "buttons": ["release"]},
            ]}, "events[1] [95, 105) ms overlaps events[0] [0, 100) ms by 5 ms"),
            ({"version": 1, "events": [
                {"at_ms": 3599999, "hold_ms": 10, "buttons": ["cross"]},
            ]}, "one-hour limit is 3600000 ms; events[0] ends at 3600009 ms"),
        )
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            timeline, output = root / "sequence.json", root / "command"
            original = b"777 0 100\n"
            output.write_bytes(original)
            for document, message in cases:
                with self.subTest(message=message):
                    timeline.write_text(json.dumps(document), encoding="utf-8")
                    result = self.run_cli(timeline, output)
                    self.assertEqual(result.returncode, 2, result.stderr)
                    self.assertIn(message, result.stderr)
                    self.assertNotIn("Queued", result.stdout)
                    self.assertEqual(output.read_bytes(), original)

    def test_integer_bounds(self):
        for field, values in {"at_ms": [-1, True, 1.5, 3600001], "hold_ms": [0, True, 5001]}.items():
            for value in values:
                with self.subTest(field=field, value=value):
                    document = copy.deepcopy(self.document)
                    document["events"][0][field] = value
                    with self.assertRaises(ValueError):
                        pad_timeline.compile_timeline(document, 1)

    def test_schema_validation(self):
        for document in [None, [], {}, {"version": True, "events": []}, {"version": 2, "events": []},
                         {"version": 1, "events": []}, {"version": 1, "events": [{}]},
                         dict(self.document, unknown=1)]:
            with self.subTest(document=document):
                with self.assertRaises(ValueError):
                    pad_timeline.compile_timeline(document, 1)

    def test_repetition_bounds(self):
        for repeat, gap in [(0, 0), (4097, 0), (True, 0), (1, -1), (4096, 3600000)]:
            with self.assertRaises(ValueError):
                pad_timeline.compile_timeline(self.document, 1, repeat, gap)
        for delay in (-1, 3600001, True):
            with self.assertRaises(ValueError):
                pad_timeline.compile_timeline(self.document, 1, start_delay_ms=delay)

    def test_repeated_event_count_at_capacity(self):
        rows = pad_timeline.compile_timeline(self.document, 42, 2048, 0).splitlines()
        self.assertEqual(rows[0], "APS5_PAD_TIMELINE 1 42 4096")
        self.assertEqual(len(rows) - 1, 4096)
        self.assertEqual(rows[1:3], ["200 100 18432", "500 200 64"])
        self.assertEqual(rows[2047:2051], [
            "716300 100 18432", "716600 200 64", "717000 100 18432", "717300 200 64",
        ])
        self.assertEqual(rows[-2:], ["1433100 100 18432", "1433400 200 64"])
        with self.assertRaisesRegex(ValueError, "largest legal repeat is 2048"):
            pad_timeline.compile_timeline(self.document, 42, 2049, 0)

    def test_command_file_fits_the_runtime_read_limit(self):
        document = {"version": 1, "events": [
            {"at_ms": 0, "hold_ms": 1, "buttons": ["cross"], "left_stick": [255, 255], "right_stick": [255, 255]}]}
        self.assertEqual(len(pad_timeline.compile_timeline(document, 10**6, 2297, 0).encode("ascii")), 64 * 1024)
        with self.assertRaisesRegex(ValueError, "largest legal repeat is 2296"):
            pad_timeline.compile_timeline(document, 10**7, 2297, 0)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            timeline, output = root / "sequence.json", root / "command"
            original = b"777 0 100\n"
            output.write_bytes(original)
            timeline.write_text(json.dumps(document), encoding="utf-8")
            result = self.run_cli(timeline, output, "--repeat", "4096", "--gap-ms", "0")
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertIn("largest legal repeat is", result.stderr)
            self.assertNotIn("Queued", result.stdout)
            self.assertEqual(output.read_bytes(), original)

    def test_repeated_duration_includes_inter_iteration_gaps_only(self):
        document = {"version": 1, "events": [{"at_ms": 0, "hold_ms": 5000, "buttons": ["cross"]}]}
        self.assertEqual(
            pad_timeline.compile_timeline(document, 42, 2, 3590000),
            "APS5_PAD_TIMELINE 1 42 2\n0 5000 16384\n3595000 5000 16384\n")
        with self.assertRaisesRegex(ValueError, "largest legal repeat is 1"):
            pad_timeline.compile_timeline(document, 42, 2, 3590001)

    def test_cli_rejects_start_delay_that_pushes_timeline_past_one_hour(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            timeline, output = root / "sequence.json", root / "command"
            timeline.write_text(json.dumps({"version": 1, "events": [
                {"at_ms": 3599501, "hold_ms": 100, "buttons": ["cross"]},
            ]}), encoding="utf-8")
            original = b"777 0 100\n"
            output.write_bytes(original)
            result = self.run_cli(timeline, output, "--start-delay-ms", "500")
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertIn("largest legal repeat is 0", result.stderr)
            self.assertNotIn("Queued", result.stdout)
            self.assertEqual(output.read_bytes(), original)

    def test_sequence_bounds(self):
        for sequence in [0, -1, True, 2**64]:
            with self.assertRaises(ValueError):
                pad_timeline.compile_timeline(self.document, sequence)

    def test_maximum_duration(self):
        document = {"version": 1, "events": [{"at_ms": 3599999, "hold_ms": 1, "buttons": ["cross"]}]}
        self.assertIn("3599999 1", pad_timeline.compile_timeline(document, 2**64 - 1))
        with self.assertRaises(ValueError):
            pad_timeline.compile_timeline(document, 1, 2)

    @unittest.skipUnless(os.name == "posix", "POSIX file permissions")
    def test_replacement_preserves_shared_command_permissions(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "command"
            path.write_text("previous\n", encoding="utf-8")
            path.chmod(0o640)
            metadata = path.stat()
            pad_timeline.queue_timeline(path, "new\n")
            self.assertEqual(path.read_bytes(), b"new\n")
            self.assertEqual(stat.S_IMODE(path.stat().st_mode), 0o640)
            self.assertEqual((path.stat().st_uid, path.stat().st_gid), (metadata.st_uid, metadata.st_gid))

    def test_atomic_replace_and_cleanup(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "command"
            pad_timeline.queue_timeline(path, "new\n")
            self.assertEqual(path.read_bytes(), b"new\n")
            with mock.patch("pad_timeline.os.replace", side_effect=OSError("denied")):
                with self.assertRaises(OSError):
                    pad_timeline.queue_timeline(path, "wrong\n")
            self.assertEqual(path.read_bytes(), b"new\n")
            self.assertEqual(list(Path(directory).iterdir()), [path])

    @unittest.skipUnless(os.name == "nt", "Windows command-file sharing")
    def test_both_tools_queue_while_runtime_reader_is_open(self):
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.CreateFileW.argtypes = [ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_uint32,
                                       ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p]
        kernel.CreateFileW.restype = ctypes.c_void_p
        kernel.CloseHandle.argtypes = [ctypes.c_void_p]
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            command = root / "input.cmd"
            timeline = root / "timeline.json"
            timeline.write_text(json.dumps({"version": 1, "events": [
                {"at_ms": 0, "hold_ms": 300, "buttons": ["cross"]}]}), encoding="utf-8")
            for script, arguments in (("pad_input.py", [command, "cross"]),
                                      ("pad_timeline.py", [timeline, command])):
                previous = b"1 0 50\n"
                command.write_bytes(previous)
                reader = kernel.CreateFileW(str(command), 0x80000000, 7, None, 3, 0x80, None)
                self.assertNotEqual(reader, ctypes.c_void_p(-1).value)
                try:
                    result = subprocess.run([sys.executable, str(Path(pad_input.__file__).with_name(script)),
                                             *map(str, arguments)], capture_output=True, text=True, timeout=10)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertNotEqual(command.read_bytes(), previous)
                finally:
                    kernel.CloseHandle(reader)

    def run_cli(self, timeline, output, *arguments):
        env = dict(os.environ, PYTHONIOENCODING="utf-8")
        return subprocess.run([sys.executable, str(Path(pad_timeline.__file__)), str(timeline), str(output), *arguments],
                              capture_output=True, encoding="utf-8", timeout=5, env=env)

    def test_cli_roundtrip_and_invalid_input_preservation(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            timeline, output = root / "sequence.json", root / "command"
            timeline.write_text(json.dumps(self.document), encoding="utf-8")
            self.assertEqual(self.run_cli(timeline, output).returncode, 0)
            original = output.read_bytes()
            timeline.write_text('{"version":2}', encoding="utf-8")
            self.assertEqual(self.run_cli(timeline, output).returncode, 2)
            self.assertEqual(output.read_bytes(), original)

    def test_duplicate_timeline_fields_do_not_replace_a_queued_command(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            timeline, output = root / "sequence.json", root / "command"
            original = b"777 0 100\n"
            output.write_bytes(original)
            for text, field in (
                    ('{"version":1,"events":[],"events":[{"at_ms":0,"hold_ms":100,"buttons":["cross"]}]}', "events"),
                    ('{"version":1,"events":[{"at_ms":0,"hold_ms":100,"buttons":["cross"],"buttons":["circle"]}]}', "buttons")):
                with self.subTest(field=field):
                    timeline.write_text(text, encoding="utf-8")
                    result = self.run_cli(timeline, output)
                    self.assertEqual(result.returncode, 2, result.stderr)
                    self.assertIn(f"duplicate timeline field '{field}'", result.stderr)
                    self.assertEqual(output.read_bytes(), original)

    def test_input_alias_protection(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            timeline = root / "sequence.json"
            original = json.dumps(self.document)
            timeline.write_text(original, encoding="utf-8")
            self.assertEqual(self.run_cli(timeline, timeline).returncode, 2)
            linked = root / "hardlink"
            try:
                os.link(timeline, linked)
            except NotImplementedError:
                self.skipTest("hard links are unavailable")
            except OSError as error:
                unsupported = {
                    getattr(errno, name, None)
                    for name in ("EPERM", "EACCES", "ENOTSUP", "EOPNOTSUPP", "EXDEV", "EMLINK")
                } - {None}
                if error.errno not in unsupported and getattr(error, "winerror", None) not in (1, 5):
                    raise
                self.skipTest("hard links are unavailable")
            self.assertEqual(self.run_cli(timeline, linked).returncode, 2)
            self.assertEqual(timeline.read_text(encoding="utf-8"), original)

    def test_invalid_existing_timeline_can_be_replaced_after_sequence_exhaustion(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            timeline, output = root / "sequence.json", root / "command"
            timeline.write_text(json.dumps(self.document), encoding="utf-8")
            for body in ["", "0 100 16384\n", "0 100 16384\n99 100 64\n",
                         "0 100 16384\n100 100 64\nextra\n"]:
                with self.subTest(body=body):
                    output.write_text(f"APS5_PAD_TIMELINE 1 {2**64 - 1} 2\n{body}", encoding="utf-8")
                    with mock.patch.object(sys, "argv", ["pad_timeline.py", str(timeline), str(output)]), \
                            mock.patch.object(pad_input.time, "monotonic_ns", return_value=1), \
                            contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                        pad_timeline.main()
                    self.assertEqual(output.read_text(encoding="utf-8"),
                                     "APS5_PAD_TIMELINE 1 1 2\n200 100 18432\n500 200 64\n")

    def test_valid_existing_timeline_sequence_exhaustion_preserves_command(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            timeline, output = root / "sequence.json", root / "command"
            timeline.write_text(json.dumps(self.document), encoding="utf-8")
            original = pad_timeline.compile_timeline(self.document, 2**64 - 1)
            output.write_text(original, encoding="utf-8")
            result = self.run_cli(timeline, output)
            self.assertEqual(result.returncode, 2)
            self.assertIn("sequence is exhausted", result.stderr)
            self.assertEqual(output.read_text(encoding="utf-8"), original)

    def test_cli_writes_the_command_target_without_replacing_its_alias(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            timeline = root / "sequence.json"
            timeline.write_text(json.dumps(self.document), encoding="utf-8")
            target = root / "active.cmd"
            link = root / "controller.cmd"
            try:
                link.symlink_to(target.name)
            except (OSError, NotImplementedError):
                self.skipTest("symbolic links are unavailable")
            target.write_bytes(b"18446744073709550000 16384 300\n")
            result = self.run_cli(timeline, link)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertTrue(link.is_symlink())
            self.assertEqual(os.readlink(link), target.name)
            self.assertEqual(target.read_bytes(), pad_timeline.compile_timeline(
                self.document, 18446744073709550001).encode("ascii"))

            target.unlink()
            result = self.run_cli(timeline, link)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertTrue(link.is_symlink())
            self.assertTrue(target.read_bytes().startswith(b"APS5_PAD_TIMELINE 1 "))

    def test_cli_refuses_to_write_through_a_link_to_the_timeline(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            timeline = root / "sequence.json"
            original = json.dumps(self.document)
            timeline.write_text(original, encoding="utf-8")
            link = root / "controller.cmd"
            try:
                link.symlink_to(timeline.name)
            except (OSError, NotImplementedError):
                self.skipTest("symbolic links are unavailable")
            result = self.run_cli(timeline, link)
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertIn("command file must be separate", result.stderr)
            self.assertTrue(link.is_symlink())
            self.assertEqual(timeline.read_text(encoding="utf-8"), original)

    def test_symbolic_link_loops_are_usage_errors(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            timeline = root / "sequence.json"
            timeline.write_text(json.dumps(self.document), encoding="utf-8")
            loop = root / "loop"
            try:
                loop.symlink_to(loop.name)
            except (OSError, NotImplementedError):
                self.skipTest("symbolic links are unavailable")
            for arguments in ((timeline, loop), (loop, root / "command")):
                with self.subTest(arguments=arguments):
                    result = self.run_cli(*arguments)
                    self.assertEqual(result.returncode, 2)
                    self.assertTrue(result.stderr.startswith("pad_timeline: "), result.stderr)
                    self.assertTrue(loop.is_symlink())
                    self.assertFalse((root / "command").exists())

    def test_excessively_nested_timelines_are_usage_errors(self):
        depth = sys.getrecursionlimit() + 64
        probe = "import json, sys\ntry:\n    json.loads(sys.stdin.read())\nexcept RecursionError:\n    sys.exit(3)\n"
        for _ in range(8):
            if subprocess.run([sys.executable, "-c", probe], input="[" * depth + "]" * depth, text=True,
                              encoding="utf-8", capture_output=True).returncode == 3:
                break
            depth *= 2
        else:
            self.fail("JSON decoder accepted every bounded nesting probe")
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            timeline, output = root / "sequence.json", root / "command"
            timeline.write_text("[" * (depth + 128) + "]" * (depth + 128), encoding="utf-8")
            result = self.run_cli(timeline, output)
            self.assertEqual(result.returncode, 2)
            self.assertTrue(result.stderr.startswith("pad_timeline: "), result.stderr)
            self.assertNotIn("Traceback", result.stderr)
            self.assertNotIn("must contain version and events", result.stderr)
            self.assertFalse(output.exists())

    def test_output_directory_validation(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            timeline = root / "sequence.json"
            timeline.write_text(json.dumps(self.document), encoding="utf-8")
            target_dir = root / "output_dir"
            target_dir.mkdir()
            result = self.run_cli(timeline, target_dir)
            self.assertEqual(result.returncode, 2)
            self.assertIn(f"{target_dir} is a directory", result.stderr)
            nonexistent_parent = root / "missing" / "command"
            result = self.run_cli(timeline, nonexistent_parent)
            self.assertEqual(result.returncode, 2)
            self.assertIn(f"directory does not exist: {nonexistent_parent.parent}", result.stderr)

    def test_cli_diagnostics_keep_unicode_paths_with_inherited_encodings(self):
        with tempfile.TemporaryDirectory(prefix="timeline-é-") as directory:
            root = Path(directory)
            timeline, output = root / "sequence.json", root / "output_dir"
            timeline.write_text(json.dumps(self.document), encoding="utf-8")
            output.mkdir()
            for encoding in ("utf-8", "cp1252"):
                with self.subTest(encoding=encoding), mock.patch.dict(os.environ, PYTHONIOENCODING=encoding):
                    result = self.run_cli(timeline, output)
                    self.assertEqual(result.returncode, 2)
                    self.assertIn(f"{output} is a directory", result.stderr)

    def test_sequence_advances_past_existing_command_after_clock_reset(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            timeline, output = root / "sequence.json", root / "command"
            timeline.write_text(json.dumps(self.document), encoding="utf-8")
            with mock.patch.object(sys, "argv", ["pad_timeline.py", str(timeline), str(output)]), \
                    mock.patch.object(pad_input.time, "monotonic_ns", return_value=1000), \
                    contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                output.write_text("2000 16384 300\n", encoding="utf-8")
                pad_timeline.main()
                self.assertTrue(output.read_text(encoding="utf-8").startswith("APS5_PAD_TIMELINE 1 2001 2\n"))
                pad_timeline.main()
                self.assertTrue(output.read_text(encoding="utf-8").startswith("APS5_PAD_TIMELINE 1 2002 2\n"))
                exhausted = f"{2**64 - 1} 16384 300\n"
                output.write_text(exhausted, encoding="utf-8")
                with self.assertRaises(SystemExit) as error:
                    pad_timeline.main()
            self.assertEqual(error.exception.code, 2)
            self.assertEqual(output.read_text(encoding="utf-8"), exhausted)

    def test_timeline_accepts_utf8_bom(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            timeline, output = root / "sequence.json", root / "command"
            timeline.write_text("\ufeff" + json.dumps(self.document), encoding="utf-8")
            self.assertEqual(self.run_cli(timeline, output).returncode, 0)
            self.assertTrue(output.read_text(encoding="utf-8").startswith("APS5_PAD_TIMELINE 1 "))
            self.assertIn("200 100 18432\n", output.read_text(encoding="utf-8"))

    def test_unencodable_command_path_still_reports_success(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            timeline, output = root / "sequence.json", root / "command\udcff"
            timeline.write_text(json.dumps(self.document), encoding="utf-8")
            try:
                output.touch()
                output.unlink()
            except (OSError, UnicodeError):
                self.skipTest("the file system cannot name a file with a lone surrogate")
            env = dict(os.environ, PYTHONIOENCODING="utf-8:backslashreplace")
            executable = sys.executable
            if os.name == "nt":
                executable = getattr(sys, "_base_executable", None) or executable
            result = subprocess.run([executable, str(Path(pad_timeline.__file__)), str(timeline), str(output)],
                                    capture_output=True, text=True, timeout=5, env=env)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertTrue(output.read_text(encoding="utf-8").startswith("APS5_PAD_TIMELINE 1 "))
            self.assertIn("\\udcff", result.stdout)


class IntegerRangeTests(unittest.TestCase):
    def test_integer_accepts_in_range_integers_and_refuses_others(self):
        self.assertEqual(pad_timeline.integer(5, 'x', 1, 10), 5)
        for value in (True, 2.0, 0, 11):
            with self.subTest(value=value), self.assertRaisesRegex(ValueError, 'x must be an integer between 1 and 10'):
                pad_timeline.integer(value, 'x', 1, 10)

    def test_integer_boundary_values_and_boolean_refusal(self):
        self.assertEqual(pad_timeline.integer(1, 'x', 1, 10), 1)
        self.assertEqual(pad_timeline.integer(10, 'x', 1, 10), 10)
        with self.assertRaisesRegex(ValueError, 'x must be an integer between 0 and 10'):
            pad_timeline.integer(False, 'x', 0, 10)


class TimelineLoadTests(unittest.TestCase):
    def test_load_timeline_reads_a_json_document(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'timeline.json'
            path.write_text('{"version": 1, "events": []}', encoding='utf-8')
            self.assertEqual(pad_timeline.load_timeline(path), {'version': 1, 'events': []})

    def test_load_timeline_refuses_a_duplicate_field(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'timeline.json'
            path.write_text('{"version": 1, "version": 2}', encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'duplicate timeline field'):
                pad_timeline.load_timeline(path)

    def test_load_timeline_refuses_nested_duplicate_field(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'timeline.json'
            path.write_text('{"version": 1, "events": [{"at_ms": 100, "at_ms": 200}]}', encoding='utf-8')
            with self.assertRaisesRegex(ValueError, "duplicate timeline field 'at_ms'"):
                pad_timeline.load_timeline(path)


class ClosedPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            timeline, output = root / "sequence.json", root / "command"
            timeline.write_text(json.dumps({"version": 1, "events": [
                {"at_ms": 0, "hold_ms": 100, "buttons": ["cross"]}]}), encoding="utf-8")
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            try:
                result = subprocess.run([sys.executable, str(Path(pad_timeline.__file__)), str(timeline), str(output)],
                                        stdout=write_fd, stderr=subprocess.PIPE, timeout=30)
            finally:
                os.close(write_fd)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stderr, b"")
            self.assertTrue(output.read_text(encoding="utf-8").startswith("APS5_PAD_TIMELINE 1 "))

    def test_write_stdout_ignores_absent_stdout(self):
        original = pad_timeline.sys.stdout
        try:
            pad_timeline.sys.stdout = None
            pad_timeline.write_stdout("output")
        finally:
            pad_timeline.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = pad_timeline.sys.stdout
        try:
            broken = BrokenPipe()
            pad_timeline.sys.stdout = broken
            with mock.patch.object(pad_timeline.os, "open", side_effect=OSError(24, "too many open files")):
                pad_timeline.write_stdout("output")
            self.assertIsNot(pad_timeline.sys.stdout, broken)
            pad_timeline.sys.stdout.flush()
        finally:
            pad_timeline.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = pad_timeline.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            pad_timeline.sys.stdout = broken
            with mock.patch.object(pad_timeline.os, "open", return_value=devnull), \
                    mock.patch.object(pad_timeline.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                pad_timeline.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(pad_timeline.sys.stdout, broken)
            pad_timeline.sys.stdout.flush()
        finally:
            pad_timeline.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
