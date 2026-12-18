import json
import sys
import unittest
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import behavior_replay as subject


class BehaviorTests(unittest.TestCase):
    def test_aliases(self):
        a = dict(function="read", args=[{"$handle": 1}], result={"$handle": 1})
        b = dict(a, args=[{"$handle": 4}], result={"$handle": 4})
        self.assertEqual(subject.compare_behavior([a], [b])["matching"], 1)
        b["result"] = {"$handle": 2}
        self.assertEqual(subject.compare_behavior([a], [b, b])["mismatches"]["sequence"]["retries"], 1)

    def test_threads(self):
        a = dict(thread="one", function="f", args=[], result=0)
        b = dict(a, thread="two")
        self.assertEqual(subject.compare_behavior([a, b], [b, a], "threads")["matching"], 2)
        self.assertEqual(subject.compare_behavior([a, b], [b, a])["matching"], 0)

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


if __name__ == "__main__":
    unittest.main()
