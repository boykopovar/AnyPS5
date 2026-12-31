import json
import sys
import unittest
from collections import defaultdict
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import behavior_replay as subject


class BehaviorTests(unittest.TestCase):
    def test_aliases(self):
        a = dict(function="read", args=[{"$handle": 1}], result={"$handle": 1})
        b = dict(a, args=[{"$handle": 4}], result={"$handle": 4})
        self.assertEqual(subject.compare_behavior([a], [b])["matching"], 1)
        b["result"] = {"$handle": 2}
        self.assertEqual(subject.compare_behavior([a], [b, b])["mismatches"]["sequence"]["retries"], 1)

    def test_retry_count_stops_at_a_nested_argument_type_change(self):
        expected = dict(function="read", args=[{"flags": [1]}], result=0)
        failed = dict(expected, result=-1)
        for changed in (True, 1.0):
            actual = [failed, failed, dict(failed, args=[{"flags": [changed]}]), failed]
            result = subject.compare_behavior([expected], actual)
            self.assertEqual(result["mismatches"]["sequence"]["retries"], 1)


    def test_threads(self):
        a = dict(thread="one", function="f", args=[], result=0)
        b = dict(a, thread="two")
        self.assertEqual(subject.compare_behavior([a, b], [b, a], "threads")["matching"], 2)
        self.assertEqual(subject.compare_behavior([a, b], [b, a])["matching"], 0)

    def test_missing_thread_preserves_unrelated_identities(self):
        for kind in ("$handle", "$pointer"):
            with self.subTest(kind=kind):
                extra = dict(thread="a", function="read", args=[{kind: 1}], result=0)
                first = dict(extra, thread="b", args=[{kind: 2}])
                second = dict(first, thread="c")
                reference = [extra, first, second]
                actual = [dict(second, args=[{kind: 7}]), dict(first, args=[{kind: 7}])]
                for left, right in ((reference, actual), (actual, reference)):
                    result = subject.compare_behavior(left, right, "threads")
                    self.assertEqual(result["matching"], 2)
                    self.assertEqual(list(result["mismatches"]), ["a"])
                actual[0] = dict(second, args=[{kind: 8}])
                result = subject.compare_behavior(reference, actual, "threads")
                self.assertEqual(list(result["mismatches"]), ["a", "c"])

    def test_track_errors_locate_the_offending_call(self):
        row = dict(function="f", args=[], result=0)
        tagged = dict(row, thread="worker", case="read")
        with self.assertRaisesRegex(ValueError, "actual call 2: .*thread"):
            subject.compare_behavior([tagged], [tagged, row], "threads")
        with self.assertRaisesRegex(ValueError, "reference call 1: .*case"):
            subject.compare_behavior([row], [tagged], "cases")
        with self.assertRaisesRegex(ValueError, "actual call 3: duplicate case from call 1"):
            subject.compare_behavior([tagged], [tagged, dict(tagged, case="write"), tagged], "cases")


    def test_cases(self):
        a = dict(case="a", function="f", args=[], result=0, outputs=[0.1], callbacks=["a", "b"])
        b = dict(a, case="b")
        result = subject.compare_behavior([a, b], [dict(b, callbacks=["b", "a"]), dict(a, outputs=[0.11])],
                                          "cases", 0.02)
        self.assertEqual(list(result["mismatches"]), ["b"])
        with self.assertRaises(ValueError):
            subject.compare_behavior([a, a], [a], "cases")

    def test_handle_scope_depends_on_comparison_mode(self):
        first = dict(case="a", thread="producer", function="use", args=[{"$handle": 7}], result=0)
        second = dict(first, case="b", thread="worker")
        reference = [first, second]
        actual = [dict(second, args=[{"$handle": 22}]), dict(first, args=[{"$handle": 11}])]
        self.assertEqual(subject.compare_behavior(reference, actual, "cases")["matching"], 2)
        result = subject.compare_behavior(reference, actual, "threads")
        self.assertEqual(result["matching"], 1)
        self.assertEqual(list(result["mismatches"]), ["worker"])


    def test_input(self):
        import tempfile
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "trace.jsonl"
            path.write_text(json.dumps({"args": [], "result": 0}), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "line 1"):
                list(subject.calls(path))

    def test_truncated_capture_identifies_the_file_and_record(self):
        import tempfile
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "actual.jsonl"
            valid = json.dumps(dict(function="read", args=[], result=0))
            for separator in ("\n", "\r\n", "\r"):
                prefix = (valid + separator).encode("utf-8") * 2
                for ending in ("", separator):
                    with self.subTest(separator=separator, ending=ending):
                        path.write_bytes(prefix + ('{"args":' + ending).encode("utf-8"))
                        with self.assertRaisesRegex(ValueError, r"actual[.]jsonl: line 3, column 9:"):
                            list(subject.calls(path))
                path.write_bytes(prefix + b'{"args":["\xe2\x82')
                with self.assertRaisesRegex(ValueError, r"actual[.]jsonl: line 3: .*decode"):
                    list(subject.calls(path))

    def test_missing_keys_name_the_side(self):
        left = {"a": 1, "b": 2}
        right = {"b": 2, "c": 3}
        self.assertEqual(list(subject.differences(left, right, 0)),
                         [dict(path=("a",), missing="actual"), dict(path=("c",), missing="reference")])

    def test_type_mismatch_reports_both_values(self):
        self.assertEqual(list(subject.differences({"v": 1}, {"v": "1"}, 0)),
                         [dict(path=("v",), expected=1, actual="1")])

    def test_float_tolerance_is_absolute(self):
        self.assertEqual(list(subject.differences(1.0, 1.05, 0.1)), [])
        self.assertEqual(list(subject.differences(1.0, 1.5, 0.1)), [dict(path=(), expected=1.0, actual=1.5)])
        self.assertEqual(list(subject.differences([1.0, 2.0], [1.0, 2.5], 0.1)), [dict(path=(1,), expected=2.0, actual=2.5)])

    def test_non_finite_measurement_is_rejected(self):
        for value in (float("nan"), float("inf"), float("-inf")):
            with self.assertRaisesRegex(ValueError, "non-finite"):
                subject.normalize(value, {})

    def test_identity_kinds_are_counted_apart(self):
        ids = defaultdict(dict)
        self.assertEqual(subject.normalize({"$handle": 7}, ids), {"$handle": 0})
        self.assertEqual(subject.normalize({"$pointer": "0xabc"}, ids), {"$pointer": 0})
        self.assertEqual(subject.normalize({"$handle": 7}, ids), {"$handle": 0})
        self.assertEqual(subject.normalize({"$handle": 9}, ids), {"$handle": 1})

    def test_invalid_identity_is_rejected(self):
        for value in ({"$handle": 1.5}, {"$handle": True}, {"$handle": None}):
            with self.assertRaisesRegex(ValueError, "invalid identity"):
                subject.normalize(value, {})

    def test_volatile_fields_are_ignored(self):
        base = dict(thread="one", function="f", args=[], result=0)
        self.assertEqual(subject.compare_behavior([dict(base, tid=11, time_us=1)],
                                                  [dict(base, tid=22, time_us=2)], "threads")["matching"], 1)

    def test_divergence_reports_one_based_lines_and_functions(self):
        a = dict(thread="one", function="f", args=[1], result=0)
        b = dict(thread="one", function="f", args=[1], result=5)
        result = subject.compare_behavior([a, a], [b, b], "threads")["mismatches"]["one"]
        self.assertEqual(result["matched"], 0)
        self.assertEqual((result["reference_line"], result["actual_line"]), (1, 1))
        self.assertEqual((result["reference_function"], result["actual_function"]), ("f", "f"))
        self.assertEqual(result["changes"], [dict(path=("result",), expected=0, actual=5)])

    def test_shorter_capture_names_the_missing_side(self):
        a = dict(thread="one", function="f", args=[], result=0)
        result = subject.compare_behavior([a], [a, dict(a, result=1)], "threads")["mismatches"]["one"]
        self.assertEqual(result["matched"], 1)
        self.assertIsNone(result["reference_line"])
        self.assertIsNone(result["reference_function"])
        self.assertEqual(result["actual_line"], 2)
        self.assertEqual(result["actual_function"], "f")

    def test_invalid_tolerance_is_rejected(self):
        a = dict(thread="one", function="f", args=[], result=0)
        for tolerance in (-0.5, float("inf"), float("nan")):
            with self.assertRaisesRegex(ValueError, "invalid absolute tolerance"):
                subject.compare_behavior([a], [a], "threads", tolerance)

    def test_empty_captures_are_rejected(self):
        with self.assertRaisesRegex(ValueError, "no measurements"):
            subject.compare_behavior([], [], "threads")

    def test_generator_rejects_bad_opens(self):
        open_row = dict(function="sceAudioOutOpen", args=[1, 0, 0, 256, 48000, 1], result={"$handle": 1})
        with self.assertRaisesRegex(ValueError, "duplicate port"):
            subject.generate_regression([open_row, open_row])
        for args in ([1, 0, 0, 256, 48000, 2], [1, 0, 0, 0, 48000, 1], [1, 0, 0, 8193, 48000, 1]):
            with self.assertRaisesRegex(ValueError, "duplicate port or unsupported format or grain"):
                subject.generate_regression([dict(open_row, args=args)])

    def test_generator_requires_tagged_handles_and_known_calls(self):
        with self.assertRaisesRegex(ValueError, "tag successful open handles"):
            subject.generate_regression([dict(function="sceAudioOutOpen", args=[1, 0, 0, 256, 48000, 1], result=7)])
        with self.assertRaisesRegex(ValueError, "unsupported AudioOut call"):
            subject.generate_regression([dict(function="sceAudioOutVolume", args=[1], result=0)])

    def test_generator_emits_init_and_an_output_without_data(self):
        code = subject.generate_regression([
            dict(function="sceAudioOutInit", args=[], result=0),
            dict(function="sceAudioOutOpen", args=[1, 0, 0, 256, 48000, 1], result={"$handle": 1}),
            dict(function="sceAudioOutOutput", args=[{"$handle": 1}, None], result=0),
            dict(function="sceAudioOutClose", args=[{"$handle": 1}], result=0),
        ])
        self.assertIn("sceAudioOutInit()", code)
        self.assertIn("sceAudioOutOutput(port2, nullptr)", code)

    def test_generate_rejects_a_comparison_tolerance(self):
        import contextlib
        import io
        import tempfile

        with tempfile.TemporaryDirectory() as directory:
            reference = Path(directory) / "reference.jsonl"
            calls = (
                {"function": "sceAudioOutInit", "args": [], "result": 0},
                {"function": "sceAudioOutOpen", "args": [0, 1, 1, 8, 0, 1], "result": {"$handle": 7}},
                {"function": "sceAudioOutClose", "args": [{"$handle": 7}], "result": 0},
            )
            reference.write_text("\n".join(json.dumps(row) for row in calls) + "\n", encoding="utf-8")
            output = Path(directory) / "case.cpp"
            errors = io.StringIO()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(errors), \
                    patch.object(sys, "argv", ["behavior_replay.py", str(reference),
                                               "--generate", str(output), "--atol", "0.5"]), \
                    self.assertRaises(SystemExit) as raised:
                subject.main()
            self.assertEqual(raised.exception.code, 2)
            self.assertIn("--atol", errors.getvalue())
            self.assertFalse(output.exists())

    def test_generate_preserves_existing_edits(self):
        import subprocess
        import tempfile

        with tempfile.TemporaryDirectory() as directory:
            capture = Path(directory) / "calls.jsonl"
            target = Path(directory) / "case.cpp"
            capture.write_text(json.dumps(dict(function="sceAudioOutInit", args=[], result=0)), encoding="utf-8")
            command = [sys.executable, subject.__file__, capture, "--generate", target]
            first = subprocess.run(command, capture_output=True, timeout=10)
            self.assertEqual(first.returncode, 0, first.stderr)
            edited = target.read_bytes() + b"\n"
            target.write_bytes(edited)
            second = subprocess.run(command, capture_output=True, timeout=10)
            self.assertEqual(second.returncode, 2)
            self.assertNotIn(b"Traceback", second.stderr)
            self.assertEqual(target.read_bytes(), edited)


    def test_generator(self):
        handle = {"$handle": 6789}
        rows = [dict(function="sceAudioOutOpen", args=[1, 0, 0, 256, 48000, 1], result=handle),
                dict(function="sceAudioOutOutput", args=[handle, {"$pointer": "private"}], result=256),
                dict(function="sceAudioOutClose", args=[handle], result=0)]
        code = subject.generate_regression(rows)
        self.assertIn("port1Data.get()", code)
        self.assertIn("port1Data.reset();", code)
        self.assertLess(code.index("sceAudioOutClose"), code.index("port1Data.reset();"))
        self.assertNotIn("private", code)
        self.assertNotIn("6789", code)
        with self.assertRaises(ValueError):
            subject.generate_regression(rows[1:])
        with self.assertRaises(ValueError):
            subject.generate_regression(rows[:-1])


class ClosedPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        import os
        import subprocess
        import tempfile

        with tempfile.TemporaryDirectory() as directory:
            reference = Path(directory) / "reference.jsonl"
            actual = Path(directory) / "actual.jsonl"
            match = json.dumps({"function": "f", "args": [], "result": 0}) + "\n"
            reference.write_text(match, encoding="utf-8")
            for content, code in ((match, 0),
                                  (json.dumps({"function": "f", "args": [], "result": 1}) + "\n", 1)):
                with self.subTest(code=code):
                    actual.write_text(content, encoding="utf-8")
                    read_fd, write_fd = os.pipe()
                    os.close(read_fd)
                    try:
                        result = subprocess.run([sys.executable, subject.__file__, str(reference), str(actual)],
                                                stdout=write_fd, stderr=subprocess.PIPE)
                    finally:
                        os.close(write_fd)
                    self.assertEqual(result.returncode, code, result.stderr)
                    self.assertEqual(result.stderr, b"")

    def test_write_stdout_ignores_absent_stdout(self):
        original = subject.sys.stdout
        try:
            subject.sys.stdout = None
            subject.write_stdout("output")
        finally:
            subject.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = subject.sys.stdout
        try:
            broken = BrokenPipe()
            subject.sys.stdout = broken
            with patch.object(subject.os, "open", side_effect=OSError(24, "too many open files")):
                subject.write_stdout("output")
            self.assertIsNot(subject.sys.stdout, broken)
            subject.sys.stdout.flush()
        finally:
            subject.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        import os

        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = subject.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            subject.sys.stdout = broken
            with patch.object(subject.os, "open", return_value=devnull), \
                    patch.object(subject.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                subject.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(subject.sys.stdout, broken)
            subject.sys.stdout.flush()
        finally:
            subject.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
