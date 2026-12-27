import contextlib
import io
import os
from pathlib import Path
import sys
import stat
import subprocess
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pad_input


class PadInputTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.path = self.root / "command"

    def queue(self, clock, *arguments):
        with mock.patch.object(sys, "argv", ["pad_input.py", str(self.path), *arguments]), \
                mock.patch.object(pad_input.time, "monotonic_ns", return_value=clock), \
                contextlib.redirect_stdout(io.StringIO()):
            pad_input.main()
        return [token if token.startswith("touch(") else int(token)
                for token in self.path.read_text(encoding="utf-8").split()]

    @unittest.skipUnless(os.name == "posix", "POSIX file permissions")
    def test_replacement_keeps_shared_command_mode(self):
        self.path.write_text("1 0 1\n", encoding="utf-8")
        self.path.chmod(0o640)
        self.assertEqual(self.queue(1000, "cross"), [1000, 16384, 300])
        self.assertEqual(stat.S_IMODE(self.path.stat().st_mode), 0o640)

    @unittest.skipUnless(os.name == "posix" and os.geteuid() == 0, "requires a privileged POSIX writer")
    def test_privileged_replacement_remains_readable_by_original_owner(self):
        import pwd
        try:
            reader = pwd.getpwnam("nobody")
        except KeyError:
            self.skipTest("unprivileged test reader unavailable")
        self.root.chmod(0o755)
        self.path.write_text("1 0 1\n", encoding="utf-8")
        self.path.chmod(0o600)
        os.chown(self.path, reader.pw_uid, reader.pw_gid)
        self.queue(1000, "cross")
        result = subprocess.run([sys.executable, "-c",
            "import sys; from pathlib import Path; print(Path(sys.argv[1]).read_text(), end='')",
            str(self.path)], user=reader.pw_uid, group=reader.pw_gid, capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "1000 16384 300\n")
        self.assertEqual((self.path.stat().st_uid, self.path.stat().st_gid), (reader.pw_uid, reader.pw_gid))

    def test_persistent_command_is_advanced_after_clock_reset(self):
        self.path.write_text("2000 16384 300\n", encoding="utf-8")
        initialized_sequence = 2000
        command = self.queue(1000, "down")
        self.assertGreater(command[0], initialized_sequence)
        self.assertEqual(command[1:], [64, 300])
        self.assertEqual(self.queue(1001, "cross"), [command[0] + 1, 16384, 300])

    def symlink_command(self, target):
        try:
            self.path.symlink_to(target)
        except OSError as error:
            if getattr(error, "winerror", None) == 1314:
                self.skipTest("Windows symlink creation requires privileges")
            raise

    def test_queue_updates_symlink_target_without_replacing_link(self):
        target_dir = self.root / "target"
        target_dir.mkdir()
        target = target_dir / "command"
        target.write_bytes(b"2000 16384 300\n")
        relative_target = Path("target") / "command"
        self.symlink_command(relative_target)
        self.assertEqual(self.queue(1000, "down"), [2001, 64, 300])
        self.assertEqual(target.read_bytes(), b"2001 64 300\n")
        self.assertEqual(self.path.readlink(), relative_target)
        target.unlink()
        self.assertEqual(self.queue(1000, "cross"), [1000, 16384, 300])
        self.assertEqual(target.read_bytes(), b"1000 16384 300\n")
        self.assertEqual(self.path.readlink(), relative_target)

    def test_symlink_loop_is_a_usage_error_even_if_resolve_returns_the_link(self):
        self.symlink_command(self.path.name)
        for resolution in (contextlib.nullcontext(), mock.patch.object(Path, "resolve", return_value=self.path)):
            with self.subTest(resolution=type(resolution).__name__):
                errors = io.StringIO()
                with resolution, contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as error:
                    self.queue(1000, "down")
                self.assertEqual(error.exception.code, 2)
                self.assertIn("loop", errors.getvalue().lower())
                self.assertEqual(self.path.readlink(), Path(self.path.name))
                self.assertEqual(list(self.root.iterdir()), [self.path])

    def test_previous_command_size_limit_matches_runtime(self):
        for command in (b"2000 16384 300\n", b"APS5_PAD_TIMELINE 1 2000 1\n0 1 16384\n"):
            for length, expected in ((65536, 2001), (65537, 1000)):
                with self.subTest(command=command, length=length):
                    self.path.write_bytes(command.ljust(length, b" "))
                    self.assertEqual(self.queue(1000, "down"), [expected, 64, 300])

    @unittest.skipUnless(hasattr(os, "mkfifo"), "named pipes require POSIX")
    def test_controller_writers_reject_a_named_pipe_without_opening_it_for_writes(self):
        os.mkfifo(self.path)
        timeline = self.root / "timeline.json"
        timeline.write_text('{"version":1,"events":[{"at_ms":0,"hold_ms":10,"buttons":["cross"]}]}', encoding="utf-8")
        tools = Path(pad_input.__file__).parent
        commands = (
            [tools / "pad_input.py", self.path, "cross"],
            [tools / "pad_timeline.py", timeline, self.path],
        )
        for script, *arguments in commands:
            with self.subTest(script=script.name):
                result = subprocess.run([sys.executable, script, *arguments], capture_output=True, text=True, timeout=2)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertIn("command file must be a regular file", result.stderr)
                self.assertTrue(stat.S_ISFIFO(self.path.stat().st_mode))

    def test_timeline_command_is_advanced_after_clock_reset(self):
        self.path.write_text("APS5_PAD_TIMELINE 1 2000 1\n0 100 16384\n", encoding="utf-8")
        self.assertEqual(self.queue(1000, "down"), [2001, 64, 300])

    def test_malformed_timeline_bodies_do_not_exhaust_sequence(self):
        maximum = 2**64 - 1
        cases = [
            (1, b""), (2, b"0 100 16384\n"), (1, b"\n"),
            (1, b"0 100\n"), (1, b"010016384\n"), (1, b"0 100 16384 extra\n"),
            (1, b"0 0 16384\n"), (1, b"0 5001 16384\n"),
            (1, b"0 100 1\n"), (1, b"0 100 18446744073709551616\n"),
            (1, b"18446744073709551616 100 16384\n"),
            (1, b"0 18446744073709551616 16384\n"),
            (1, b"-0 100 16384\n"), (1, b"0 1_00 16384\n"),
            (1, b"0 100 0x4000\n"), (1, b"3599999 2 16384\n"),
            (1, b"3600000 1 16384\n"), (2, b"0 100 16384\n99 100 64\n"),
            (2, b"100 100 16384\n0 100 64\n"),
            (1, b" " * 116 + b"0 100 16384\n"),
            (1, b" " * 116 + b"0 100 16384"),
            (1, b" " * 117 + b"0 100 16384\n"),
            (1, b" " * 117 + b"0 100 16384"),
            (1, b"0 100 16384\0" + b" " * 115 + b"\n"),
            (1, b"0 100 16384\0" + b" " * 117 + b"\n"),
            (1, b"0 100 16384\n0 100 64\n"),
            (1, b"0 100 16384\ntrailing\n"),
            (1, b"0 100 16384\n" + b" " * 4096 + b"extra"),
            (1, b"0 100 16384 255\n"), (1, b"0 100 16384 255 128\n"), (1, b"0 100 16384 255 128 128\n"),
            (1, b"0 100 16384 255 128 128 128 128\n"), (1, b"0 100 16384 256 128 128 128\n"),
            (1, b"0 100 16384 255 128 128 x\n"),
        ]
        for count, body in cases:
            with self.subTest(count=count, body=body):
                self.path.write_bytes(f"APS5_PAD_TIMELINE 1 {maximum} {count}\n".encode() + body)
                self.assertEqual(self.queue(1, "down"), [1, 64, 300])

    def test_valid_timeline_boundaries_preserve_sequence(self):
        bodies = [
            b"+0 +5000 +7405566\n5000 1 0\n3599999 1 16384\n \t\r\n\v\f",
            b" " * 117 + b"0 1 16384\n1 1 0\n2 1 0",
            b"0+100+16384\n100 100 64\n200 1 0\n",
            b"0 100 16384\x00-1\n100 100 64\n200 1 0\n",
            b"0 100 16384\n100 100 64\n" + b" " * 119 + b"200 1 0",
            b"0 100 16384 255 0 128 128\n100 100 64\n200 1 0 0 255 +255 +0\n",
            b"0+100+16384+255+0+128+128\n100 100 64\n200 1 0\n",
        ]
        for body in bodies:
            with self.subTest(body=body):
                self.path.write_bytes(b"APS5_PAD_TIMELINE +1 +2000 +3\n" + body)
                self.assertEqual(self.queue(1000, "down"), [2001, 64, 300])

    def test_timeline_header_requires_whitespace_between_fields(self):
        maximum = 2**64 - 1
        for header in (
            b"APS5_PAD_TIMELINE 1+2000+1\n",
            b"APS5_PAD_TIMELINE 1 2000+1\n",
            f"APS5_PAD_TIMELINE 1+{maximum}+1\n".encode(),
        ):
            with self.subTest(header=header):
                self.path.write_bytes(header + b"0 100 16384\n")
                self.assertEqual(self.queue(1000, "down"), [1000, 64, 300])

    def test_timeline_header_line_limit_matches_runtime(self):
        for spaces, expected in ((100, 2001), (101, 1000)):
            with self.subTest(spaces=spaces):
                self.path.write_bytes(b" " * spaces + b"APS5_PAD_TIMELINE 1 2000 1\n0 100 16384\n")
                self.assertEqual(self.queue(1000, "down"), [expected, 64, 300])

    def test_timeline_text_end_marker_matches_host_text_mode(self):
        for body in [b"0 100 16384\n\x1aignored", b"0 100 16384\x1aignored"]:
            with self.subTest(body=body):
                self.path.write_bytes(b"APS5_PAD_TIMELINE 1 2000 1\n" + body)
                expected = 2001 if os.name == "nt" else 1000
                self.assertEqual(self.queue(1000, "down"), [expected, 64, 300])

    def test_timeline_header_text_end_marker_prevents_event_reads_on_windows(self):
        self.path.write_bytes(b"APS5_PAD_TIMELINE 1 2000 1\0\x1a\n0 100 16384\n")
        expected = 1000 if os.name == "nt" else 2001
        self.assertEqual(self.queue(1000, "down"), [expected, 64, 300])

    def test_timeline_event_crlf_at_runtime_line_capacity_matches_runtime(self):
        for spaces, ending, expected in (
            (115, b"\r\n", 2000),
            (115, b"\r", 2000),
            (115, b"\r\r\n", 0),
            (116, b"\r\n", 0),
        ):
            payload = b"APS5_PAD_TIMELINE 1 2000 1\r\n" + b" " * spaces + b"0 100 16384" + ending
            for host in ("nt", "posix"):
                with self.subTest(host=host, spaces=spaces, ending=ending):
                    self.path.write_bytes(payload)
                    with mock.patch.object(pad_input.os, "name", host):
                        self.assertEqual(pad_input.previous_sequence(self.path), expected)
            self.path.write_bytes(payload)
            self.assertEqual(self.queue(1000, "down"), [2001 if expected else 1000, 64, 300])

    def test_timeline_event_count_at_capacity_preserves_sequence(self):
        body = b"".join(f"{index} 1 0\n".encode() for index in range(4096))
        self.path.write_bytes(b"APS5_PAD_TIMELINE 1 2000 4096\n" + body)
        self.assertEqual(self.queue(1000, "down"), [2001, 64, 300])

    def test_valid_maximum_timeline_sequence_is_exhausted(self):
        original = f"APS5_PAD_TIMELINE 1 {2**64 - 1} 1\n3599999 1 16384\n"
        self.path.write_text(original, encoding="utf-8")
        errors = io.StringIO()
        with contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as error:
            self.queue(1, "down")
        self.assertEqual(error.exception.code, 2)
        self.assertIn("sequence is exhausted", errors.getvalue())
        self.assertEqual(self.path.read_text(encoding="utf-8"), original)

    def test_equal_clock_still_produces_new_pulses(self):
        first = self.queue(1000, "cross")
        second = self.queue(1000, "down")
        self.assertGreater(second[0], first[0])
        self.assertEqual(second[1:], [64, 300])

    def test_clock_newer_than_existing_command_is_retained(self):
        self.path.write_text("1000 16384 300\n", encoding="utf-8")
        self.assertEqual(self.queue(2000, "release", "--hold-ms", "1"), [2000, 0, 1])

    def test_fresh_command_preserves_pulse_and_stick_schema(self):
        self.assertEqual(self.queue(1000, "cross", "--hold-ms", "5000", "--left-stick", "255", "0"),
                         [1000, 16384, 5000, 255, 0, 128, 128])
        self.assertEqual(self.queue(2000, "release", "--right-stick", "0", "255"),
                         [2000, 0, 300, 128, 128, 0, 255])

    def test_touchpad_halves_queue_their_bits_and_preserve_sequence(self):
        self.assertEqual(self.queue(1000, "touch-left"), [1000, 0x200000, 300])
        self.assertEqual(self.queue(1000, "touch-right"), [1001, 0x400000, 300])

    def test_joined_buttons_are_pressed_together(self):
        self.assertEqual(self.queue(1000, "l1+r1"), [1000, 0x400 | 0x800, 300])
        self.assertEqual(self.queue(1000, "cross+square+up", "--hold-ms", "40"), [1001, 0x4000 | 0x8000 | 0x10, 40])

    def test_invalid_joined_buttons_report_error_and_preserve_command(self):
        original = "2000 16384 300\n"
        for button in ["l1+nothing", "l1+release", "l1+l1", "l1+", "+r1"]:
            with self.subTest(button=button):
                self.path.write_text(original, encoding="utf-8")
                errors = io.StringIO()
                with contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as error:
                    self.queue(1000, button)
                self.assertEqual(error.exception.code, 2)
                self.assertIn("invalid button", errors.getvalue())
                self.assertEqual(self.path.read_text(encoding="utf-8"), original)

    def test_touch_coordinates_preserve_id_and_allow_explicit_lift(self):
        self.assertEqual(self.queue(1000, "release", "--hold-ms", "5000", "--touch", "1919", "942", "127", "1"),
                         [1000, 0, 5000, "touch(1919,942,127,1)"])
        self.assertEqual(self.queue(1000, "release", "--touch", "0", "942", "127", "1"),
                         [1001, 0, 300, "touch(0,942,127,1)"])
        self.assertEqual(self.queue(1000, "release", "--hold-ms", "1", "--touch", "0", "0", "127", "0"),
                         [1002, 0, 1, "touch(0,0,127,0)"])
        self.assertEqual(self.queue(1000, "cross", "--left-stick", "0", "255", "--touch", "0", "0", "0", "1"),
                         [1003, 16384, 300, 0, 255, 128, 128, "touch(0,0,0,1)"])

    def test_touch_confirmation_reports_active_and_lifted_contacts_and_preserves_omitted_output(self):
        cases = (
            (["release", "--touch", "117", "205", "8", "1"],
             "1000 0 300 touch(117,205,8,1)\n",
             f"Queued release for 300 ms with touch contact 8 at (117, 205) active in {self.path}\n"),
            (["release", "--left-stick", "0", "255", "--touch", "117", "205", "8", "0"],
             "1001 0 300 0 255 128 128 touch(117,205,8,0)\n",
             f"Queued release with sticks 0 255 128 128 for 300 ms with touch contact 8 at (117, 205) lifted in {self.path}\n"),
            (["release"], "1002 0 300\n", f"Queued release for 300 ms in {self.path}\n"),
            (["release", "--left-stick", "0", "255"], "1003 0 300 0 255 128 128\n",
             f"Queued release with sticks 0 255 128 128 for 300 ms in {self.path}\n"),
        )
        for index, (arguments, command, confirmation) in enumerate(cases):
            with self.subTest(arguments=arguments):
                self.path.unlink(missing_ok=True)
                output = io.StringIO()
                with mock.patch.object(sys, "argv", ["pad_input.py", str(self.path), *arguments]), \
                        mock.patch.object(pad_input.time, "monotonic_ns", return_value=1000 + index), \
                        contextlib.redirect_stdout(output):
                    pad_input.main()
                self.assertEqual(self.path.read_bytes().decode("utf-8"), command)
                self.assertEqual(output.getvalue(), confirmation)

    def test_full_dualsense_touch_height_preserves_sequence(self):
        for y in (942, 943, 1079):
            with self.subTest(y=y):
                self.path.write_text(f"2000 0 300 touch(1919,{y},127,1)\n", encoding="utf-8")
                self.assertEqual(self.queue(1000, "release", "--touch", "1919", str(y), "127", "1"),
                                 [2001, 0, 300, f"touch(1919,{y},127,1)"])

    def test_invalid_touch_arguments_preserve_command(self):
        original = "2000 0 300 touch(100,200,3,1)\n"
        for coordinates in [(1920, 0, 0, 1), (0, 1080, 0, 1), (0, 0, 128, 1), (0, 0, 0, 2), (-1, 0, 0, 1), (0, -1, 0, 1)]:
            with self.subTest(coordinates=coordinates):
                self.path.write_text(original, encoding="utf-8")
                with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
                    self.queue(1000, "release", "--touch", *map(str, coordinates))
                self.assertEqual(error.exception.code, 2)
                self.assertEqual(self.path.read_text(encoding="utf-8"), original)

    def test_invalid_touch_file_does_not_preserve_sequence(self):
        for token in ["touch(1920,0,0,1)", "touch(0,1080,0,1)", "touch(0,0,128,1)", "touch(0,0,0,2)",
                      "touch(-1,0,0,1)", "touch(0,0,0)", "touch(0,0,0,1,1)", "touch(0,,0,1)", "touch(0,0,0,1)x"]:
            with self.subTest(token=token):
                self.path.write_text(f"2000 0 300 {token}\n", encoding="utf-8")
                self.assertEqual(self.queue(1000, "release"), [1000, 0, 300])


    def test_valid_stick_command_and_unsigned_tokens_preserve_sequence(self):
        self.path.write_text("+2000 +16384 +300 +0 +255 +128 +128\n", encoding="utf-8")
        self.assertEqual(self.queue(1000, "release"), [2001, 0, 300])

    def test_crlf_and_line_limit_match_runtime(self):
        for spaces, ending, expected in (
            (112, b"\n", 2000),
            (112, b"\r\n", 2000),
            (112, b"\r", 2000),
            (112, b"\r\r\n", 0),
            (113, b"\n", 0),
            (113, b"\r\n", 0),
        ):
            payload = b" " * spaces + b"2000 16384 300" + ending
            for host in ("nt", "posix"):
                with self.subTest(host=host, spaces=spaces, ending=ending):
                    self.path.write_bytes(payload)
                    with mock.patch.object(pad_input.os, "name", host):
                        self.assertEqual(pad_input.previous_sequence(self.path), expected)
            self.path.write_bytes(payload)
            self.assertEqual(self.queue(1000, "down"), [2001 if expected else 1000, 64, 300])

    def test_pulse_nul_termination_preserves_sequence(self):
        for pulse in [b"2000 16384 300", b"2000 0 300 0 255 128 128",
                      b"2000 0 300 touch(100,200,3,1)"]:
            with self.subTest(pulse=pulse):
                self.path.write_bytes(pulse + b"\0-ignored\n")
                self.assertEqual(self.queue(1000, "down"), [2001, 64, 300])

    def test_nul_does_not_hide_invalid_or_overlong_pulse(self):
        self.path.write_bytes(b"2000 16384 300\0" + b" " * 111 + b"\n")
        self.assertEqual(self.queue(1000, "down"), [2001, 64, 300])
        for pulse in [b"2000 16384\0 300\n", b"2000 1 300\0ignored\n",
                      b"2000 16384 300\0" + b" " * 112 + b"\n",
                      b"2000 16384 300\0" + b" " * 114 + b"\n"]:
            with self.subTest(pulse=pulse):
                self.path.write_bytes(pulse)
                self.assertEqual(self.queue(1000, "down"), [1000, 64, 300])

    def test_pulse_text_end_marker_matches_host_text_mode(self):
        for data in (
            b"2000 16384 300\x1aignored\n",
            b" " * 112 + b"2000 16384 300\r\x1a" + b"x" * 200,
        ):
            for host, expected in (("nt", 2000), ("posix", 0)):
                with self.subTest(data=data, host=host):
                    self.path.write_bytes(data)
                    with mock.patch.object(pad_input.os, "name", host):
                        self.assertEqual(pad_input.previous_sequence(self.path), expected)
            self.path.write_bytes(data)
            self.assertEqual(self.queue(1000, "down"), [2001 if os.name == "nt" else 1000, 64, 300])

    def test_nul_terminated_exhausted_pulse_preserves_command(self):
        original = f"{2**64 - 1} 16384 300".encode() + b"\0ignored\n"
        self.path.write_bytes(original)
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
            self.queue(1, "down")
        self.assertEqual(error.exception.code, 2)
        self.assertEqual(self.path.read_bytes(), original)

    def test_empty_and_malformed_commands_can_be_replaced(self):
        for text in ["", "not a command\n", "18446744073709551615 nonsense\n",
                     "18446744073709551616 16384 300\n", "2000 1 300\n", "2000 16384 0\n",
                     "2000 16384 5001\n", "2000 16384 300 0 256 128 128\n",
                     "2000 16384 300 extra\n", "2_000 16384 300\n", "-2000 16384 300\n",
                     "0 16384 300\n", " " * 128 + "2000 16384 300\n",
                     "APS5_PAD_TIMELINE 2 2000 1\n", "APS5_PAD_TIMELINE 1 0 1\n", "APS5_PAD_TIMELINE 1 2000 0\n",
                     "APS5_PAD_TIMELINE 1 2000 4097\n", "APS5_PAD_TIMELINE 1 2000\n"]:
            with self.subTest(text=text):
                self.path.write_text(text, encoding="utf-8")
                self.assertEqual(self.queue(1000, "down"), [1000, 64, 300])

    def test_exhausted_sequence_reports_error_and_preserves_command(self):
        original = "18446744073709551615 16384 300\n"
        self.path.write_text(original, encoding="utf-8")
        errors = io.StringIO()
        with contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as error:
            self.queue(1000, "down")
        self.assertEqual(error.exception.code, 2)
        self.assertIn("sequence is exhausted", errors.getvalue())
        self.assertEqual(self.path.read_text(encoding="utf-8"), original)
        self.assertEqual(list(self.root.iterdir()), [self.path])

    def test_main_with_explicit_argv(self):
        with contextlib.redirect_stdout(io.StringIO()):
            result = pad_input.main([str(self.path), "cross"])
        self.assertEqual(result, 0)
        tokens = [int(token) for token in self.path.read_text(encoding="utf-8").split()]
        self.assertEqual(len(tokens), 3)
        self.assertEqual(tokens[1], 16384)
        self.assertEqual(tokens[2], 300)

    def test_main_reconfigures_streams(self):
        class Stream:
            def __init__(self):
                self.encoding = None
                self.errors = None

            def reconfigure(self, encoding=None, errors=None):
                self.encoding = encoding
                self.errors = errors

            def write(self, s):
                pass

            def flush(self):
                pass

        out, err = Stream(), Stream()
        with mock.patch.object(pad_input.sys, "stdout", out), mock.patch.object(pad_input.sys, "stderr", err):
            result = pad_input.main([str(self.path), "cross"])
        self.assertEqual(result, 0)
        self.assertEqual(out.encoding, "utf-8")
        self.assertEqual(out.errors, "backslashreplace")
        self.assertEqual(err.encoding, "utf-8")
        self.assertEqual(err.errors, "backslashreplace")

    def test_output_has_consistent_lf_newlines_and_utf8(self):
        self.queue(1000, "cross")
        content = self.path.read_bytes()
        self.assertTrue(content.endswith(b"\n"))
        self.assertFalse(content.endswith(b"\r\n"))
        self.assertEqual(content.decode("utf-8"), "1000 16384 300\n")

    def test_unreadable_command_file_is_not_replaced(self):
        original = "7 16384 300\n"
        self.path.write_text(original, encoding="utf-8")
        with mock.patch.object(pad_input.os, "open", side_effect=PermissionError("denied")), \
                self.assertRaises(PermissionError):
            self.queue(1000, "cross")
        self.assertEqual(self.path.read_text(encoding="utf-8"), original)
        self.assertEqual(list(self.root.iterdir()), [self.path])

    def test_missing_parent_directory_reports_error(self):
        missing = self.root / "nonexistent" / "command"
        errors = io.StringIO()
        with mock.patch.object(sys, "argv", ["pad_input.py", str(missing), "cross"]), \
                contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as error:
            pad_input.main()
        self.assertEqual(error.exception.code, 2)
        self.assertIn("directory does not exist", errors.getvalue())

    def test_directory_path_reports_error(self):
        errors = io.StringIO()
        with mock.patch.object(sys, "argv", ["pad_input.py", str(self.root), "cross"]), \
                contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as error:
            pad_input.main()
        self.assertEqual(error.exception.code, 2)
        self.assertIn("is a directory", errors.getvalue())


class ButtonMaskTests(unittest.TestCase):
    def test_button_mask_ors_joined_button_names(self):
        self.assertEqual(pad_input.button_mask('l3'), pad_input.BUTTONS['l3'])
        self.assertEqual(pad_input.button_mask('cross+circle'), pad_input.BUTTONS['cross'] | pad_input.BUTTONS['circle'])

    def test_button_mask_refuses_unknown_release_and_repeated_names(self):
        import argparse
        for value in ('bogus', 'release+cross', 'cross+cross'):
            with self.subTest(value=value), self.assertRaises(argparse.ArgumentTypeError):
                pad_input.button_mask(value)
class TimelineHeaderTests(unittest.TestCase):
    def test_timeline_sequence_refuses_a_non_timeline_header_and_other_versions(self):
        import io
        self.assertEqual(pad_input.timeline_sequence(io.BytesIO(b''), b'junk\n'), 0)
        self.assertEqual(pad_input.timeline_sequence(io.BytesIO(b''), b'APS5_PAD_TIMELINE 2 5 1\n'), 0)
class NextSequenceTests(unittest.TestCase):
    def test_next_sequence_is_positive_and_fits_64_bits_without_a_file(self):
        with tempfile.TemporaryDirectory() as directory:
            value = pad_input.next_sequence(Path(directory) / 'missing.cmd')
        self.assertGreater(value, 0)
        self.assertLess(value, 2 ** 64)


class ClosedPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            command = Path(directory) / "command"
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            try:
                result = subprocess.run([sys.executable, str(Path(pad_input.__file__)), str(command), "cross"],
                                        stdout=write_fd, stderr=subprocess.PIPE, timeout=30)
            finally:
                os.close(write_fd)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stderr, b"")
            self.assertEqual(len(command.read_text(encoding="utf-8").split()), 3)

    def test_fallback_paths_exit_zero_without_stderr_in_child_processes(self):
        child = "\n".join([
            "import os, sys",
            f"sys.path.insert(0, {str(Path(pad_input.__file__).resolve().parent)!r})",
            "import pad_input",
            "read_fd, write_fd = os.pipe()",
            "os.close(read_fd)",
            "os.dup2(write_fd, 1)",
            "os.close(write_fd)",
            "real_open = os.open",
            "def failing_open(path, flags, *args, **kwargs):",
            "    if path == os.devnull:",
            "        raise OSError(24, 'too many open files')",
            "    return real_open(path, flags, *args, **kwargs)",
            "def failing_dup2(fd, target):",
            "    raise OSError(22, 'invalid argument')",
            "if sys.argv[1] == 'open':",
            "    os.open = failing_open",
            "else:",
            "    os.dup2 = failing_dup2",
            "pad_input.write_stdout('x')",
            "pad_input.write_stdout('y')",
        ])
        with tempfile.TemporaryDirectory() as directory:
            script = Path(directory) / "fallback.py"
            script.write_text(child + "\n", encoding="utf-8")
            for mode in ("open", "dup2"):
                with self.subTest(mode=mode):
                    result = subprocess.run([sys.executable, str(script), mode], capture_output=True, timeout=30)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(result.stderr, b"")

    def test_write_stdout_ignores_absent_stdout(self):
        original = pad_input.sys.stdout
        try:
            pad_input.sys.stdout = None
            pad_input.write_stdout("output")
        finally:
            pad_input.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = pad_input.sys.stdout
        try:
            broken = BrokenPipe()
            pad_input.sys.stdout = broken
            with mock.patch.object(pad_input.os, "open", side_effect=OSError(24, "too many open files")):
                pad_input.write_stdout("output")
            self.assertIsNot(pad_input.sys.stdout, broken)
            pad_input.sys.stdout.flush()
        finally:
            pad_input.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = pad_input.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            pad_input.sys.stdout = broken
            with mock.patch.object(pad_input.os, "open", return_value=devnull), \
                    mock.patch.object(pad_input.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                pad_input.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(pad_input.sys.stdout, broken)
            pad_input.sys.stdout.flush()
        finally:
            pad_input.sys.stdout = original


class CliFileErrorTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.path = self.root / "command"
        self.original = b"2000 16384 300\n"
        self.path.write_bytes(self.original)

    def run_cli(self):
        stdout = io.StringIO()
        stderr = io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            result = pad_input.cli([str(self.path), "cross"])
        return result, stdout.getvalue(), stderr.getvalue()

    def test_cli_reports_read_failure_without_traceback_and_preserves_file(self):
        with mock.patch.object(pad_input, "next_sequence", side_effect=PermissionError("read denied")):
            result, stdout, stderr = self.run_cli()
        self.assertEqual(result, 2)
        self.assertEqual(stdout, "")
        self.assertIn("failed to read or replace controller pulse file", stderr)
        self.assertIn(str(self.path), stderr)
        self.assertNotIn("Traceback", stderr)
        self.assertEqual(self.path.read_bytes(), self.original)
        self.assertEqual(list(self.root.iterdir()), [self.path])

    def test_cli_reports_replace_failure_and_cleans_temporary_file(self):
        with mock.patch.object(pad_input, "replace_command", side_effect=PermissionError("replace denied")):
            result, stdout, stderr = self.run_cli()
        self.assertEqual(result, 2)
        self.assertEqual(stdout, "")
        self.assertIn("failed to read or replace controller pulse file", stderr)
        self.assertIn(str(self.path), stderr)
        self.assertNotIn("Traceback", stderr)
        self.assertEqual(self.path.read_bytes(), self.original)
        self.assertEqual(list(self.root.iterdir()), [self.path])

    def test_main_keeps_direct_file_errors_for_callers(self):
        with mock.patch.object(pad_input, "next_sequence", side_effect=PermissionError("read denied")):
            with self.assertRaisesRegex(PermissionError, "read denied"):
                pad_input.main([str(self.path), "cross"])


if __name__ == "__main__":
    unittest.main()
