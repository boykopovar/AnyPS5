import json
import sys
import unittest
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

    def test_cases(self):
        a = dict(case="a", function="f", args=[], result=0, outputs=[0.1], callbacks=["a", "b"])
        b = dict(a, case="b")
        result = subject.compare_behavior([a, b], [dict(b, callbacks=["b", "a"]), dict(a, outputs=[0.11])],
                                          "cases", 0.02)
        self.assertEqual(list(result["mismatches"]), ["b"])
        with self.assertRaises(ValueError):
            subject.compare_behavior([a, a], [a], "cases")

    def test_input(self):
        import tempfile
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "trace.jsonl"
            path.write_text(json.dumps({"args": [], "result": 0}), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "line 1"):
                list(subject.calls(path))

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
