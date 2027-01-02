from pathlib import Path
from types import SimpleNamespace
import contextlib
import errno
import io
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import frame_capture_minimize

FRAME_CAPTURE_MINIMIZE_TEST_SHARDS = 3


def iter_test_cases(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from iter_test_cases(test)
        else:
            yield test


def discovered_test_cases():
    suite = unittest.defaultTestLoader.loadTestsFromModule(sys.modules[__name__])
    return sorted(iter_test_cases(suite), key=lambda test: test.id())


def frame_capture_minimize_test_shard(shard, shard_count=FRAME_CAPTURE_MINIMIZE_TEST_SHARDS):
    if shard_count <= 0 or shard < 0 or shard >= shard_count:
        raise ValueError("shard index must be within the shard count")
    tests = discovered_test_cases()
    return unittest.TestSuite(test for index, test in enumerate(tests) if index % shard_count == shard)


class TestShardTests(unittest.TestCase):
    def test_shards_discover_each_case_once(self):
        discovered = [test.id() for test in discovered_test_cases()]
        sharded = [test.id() for shard in range(FRAME_CAPTURE_MINIMIZE_TEST_SHARDS)
                   for test in iter_test_cases(frame_capture_minimize_test_shard(shard))]
        self.assertEqual(sorted(sharded), sorted(discovered))
        self.assertEqual(len(sharded), len(set(sharded)))
        self.assertTrue(all(len(list(iter_test_cases(frame_capture_minimize_test_shard(shard)))) > 0
                            for shard in range(FRAME_CAPTURE_MINIMIZE_TEST_SHARDS)))


class PredicateMinimizer(frame_capture_minimize.Minimizer):
    def __init__(self, required_calls, required_chunks):
        super().__init__(SimpleNamespace(max_trials=1000, filter="filter", replay="replay", capture="capture", output="output"), re.compile("failure"))
        self.required_calls = set(required_calls)
        self.required_chunks = set(required_chunks)

    def predicate(self, calls, chunks):
        self.trials += 1
        return self.required_calls.issubset(set(range(20)) - calls) and self.required_chunks.issubset(set(range(20)) - chunks)


class FrameCaptureMinimizeTests(unittest.TestCase):
    def empty_cli(self, root, filter_source=None, replay_source=None, output=None):
        capture = root / "capture"
        capture.mkdir()
        capture_filter = root / "filter.py"
        capture_filter.write_text(filter_source or """import json, pathlib, sys
command, source, *rest = sys.argv[1:]
if command == 'inspect':
    print(json.dumps({'calls': [], 'chunks': []}))
else:
    target = pathlib.Path(rest[1])
    if target.exists() or target.is_symlink():
        print('destination already exists', file=sys.stderr)
        raise SystemExit(2)
    target.mkdir(parents=True)
""", encoding="utf-8")
        replay = root / "replay.py"
        replay.write_text(replay_source or "print('failure')\nraise SystemExit(7)\n", encoding="utf-8")
        output = output or root / "result"
        arguments = ["--capture", str(capture), "--replay", str(replay), "--filter", str(capture_filter), "--output", str(output), "--expect-exit-code", "7", "--match-regex", "failure"]
        return arguments, capture_filter, replay, output

    def test_minimizes_calls_and_chunks_while_preserving_required_units(self):
        minimizer = PredicateMinimizer({2}, {4})
        removed_calls = set()
        removed_chunks = set()
        calls, removed_calls, removed_chunks, calls_complete = minimizer.minimize([0, 2, 3], removed_calls, removed_chunks, True)
        chunks, removed_calls, removed_chunks, chunks_complete = minimizer.minimize([1, 4, 5], removed_calls, removed_chunks, False)
        self.assertTrue(calls_complete)
        self.assertTrue(chunks_complete)
        self.assertEqual(calls, [2])
        self.assertEqual(chunks, [4])
        self.assertEqual(removed_calls, {0, 3})
        self.assertEqual(removed_chunks, {1, 5})

    def test_two_rejected_singletons_finish_with_two_trials(self):
        minimizer = PredicateMinimizer({0, 1}, set())
        with patch.object(minimizer, "predicate", side_effect=[False, False, frame_capture_minimize.TrialLimitReached]) as trial:
            remaining, _, _, complete = minimizer.minimize([0, 1], set(), set(), True)
        self.assertEqual([args[0][0] for args in trial.call_args_list], [{0}, {1}])
        self.assertEqual(remaining, [0, 1])
        self.assertTrue(complete)

    def test_requires_repeated_confirmation_and_positive_trial_limit(self):
        for arguments in (("--confirm-runs", "1"), ("--max-trials", "0"), ("--replay-timeout", "0"), ("--replay-timeout", "nan"), ("--replay-timeout", "inf")):
            with self.subTest(arguments=arguments), self.assertRaises(SystemExit):
                frame_capture_minimize.parse_args(["--capture", "in", "--replay", "run", "--filter", "filter", "--output", "out", "--match-regex", "failure", "--expect-exit-code", "1", *arguments])

    def test_accepts_a_finite_positive_replay_timeout(self):
        args = frame_capture_minimize.parse_args(["--capture", "in", "--replay", "run", "--filter", "filter", "--output", "out", "--match-regex", "failure", "--expect-exit-code", "1", "--replay-timeout", "45.5"])
        self.assertEqual(args.replay_timeout, 45.5)

    def test_cli_keeps_only_units_needed_for_a_repeated_failure(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            capture = root / "capture"
            capture.mkdir()
            (capture / "capture.json").write_text(json.dumps({
                "calls": [
                    {"index": 0, "kind": "frame-start", "memory_group": None},
                    {"index": 1, "kind": "memory", "memory_group": 4},
                    {"index": 2, "kind": "memory", "memory_group": 4},
                    {"index": 3, "kind": "submit", "memory_group": None},
                    {"index": 4, "kind": "end", "memory_group": None},
                ],
                "chunks": [
                    {"index": 0, "kind": "range", "group": 4},
                    {"index": 1, "kind": "delta", "group": 4},
                    {"index": 2, "kind": "snapshot", "group": 4, "name": "trigger"},
                    {"index": 3, "kind": "snapshot", "group": 5, "name": "noise"},
                ],
            }), encoding="utf-8")
            capture_filter = root / "filter.py"
            capture_filter.write_text("""import json, pathlib, sys
command, source, *rest = sys.argv[1:]
data = json.loads((pathlib.Path(source) / 'capture.json').read_text())
if command == 'inspect':
    print(json.dumps(data))
else:
    plan_path, destination = rest
    lines = pathlib.Path(plan_path).read_text().splitlines()[1:]
    calls = {int(line.split()[1]) for line in lines if line.startswith('call ')}
    chunks = {int(line.split()[1]) for line in lines if line.startswith('chunk ')}
    data['calls'] = [item for item in data['calls'] if item['index'] not in calls]
    data['chunks'] = [item for item in data['chunks'] if item['kind'] == 'range' or item['index'] not in chunks]
    target = pathlib.Path(destination)
    target.mkdir()
    (target / 'capture.json').write_text(json.dumps(data))
""", encoding="utf-8")
            replay = root / "replay.py"
            replay.write_text("""import json, pathlib, sys
data = json.loads((pathlib.Path(sys.argv[1]) / 'capture.json').read_text())
failed = any(call['kind'] == 'submit' for call in data['calls']) and any(chunk.get('name') == 'trigger' for chunk in data['chunks'])
print('frame failure observed' if failed else 'no failure')
raise SystemExit(7 if failed else 0)
""", encoding="utf-8")
            output = root / "minimized"
            plan_output = root / "minimized.plan"
            arguments = ["--capture", str(capture), "--replay", str(replay), "--filter", str(capture_filter), "--output", str(output), "--expect-exit-code", "7", "--match-regex", "frame failure observed", "--confirm-runs", "2", "--max-trials", "20"]
            arguments.extend(["--plan-output", str(plan_output)])
            stdout = io.StringIO()
            stderr = io.StringIO()
            with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
                result = frame_capture_minimize.main(arguments)
            self.assertEqual(result, 0, stderr.getvalue())
            minimized = json.loads((output / "capture.json").read_text(encoding="utf-8"))
            self.assertEqual([call["index"] for call in minimized["calls"]], [0, 3, 4])
            self.assertEqual([chunk.get("name", chunk["kind"]) for chunk in minimized["chunks"]], ["range", "trigger"])
            self.assertEqual(plan_output.read_text(encoding="ascii"), "aps5-frame-filter 1\ncall 1\ncall 2\nchunk 1\nchunk 3\n")
            reapplied = root / "reapplied"
            result = subprocess.run([sys.executable, str(capture_filter), "apply", str(capture), str(plan_output), str(reapplied)], capture_output=True, text=True, encoding="utf-8", errors="replace")
            self.assertEqual(result.returncode, 0, result.stderr)
            replayed_capture = json.loads((reapplied / "capture.json").read_text(encoding="utf-8"))
            self.assertEqual([call["index"] for call in replayed_capture["calls"]], [call["index"] for call in minimized["calls"]])
            self.assertEqual([chunk["index"] for chunk in replayed_capture["chunks"]], [chunk["index"] for chunk in minimized["chunks"]])
            self.assertIn("explicit chunk removals: 1; dependent delta removals (automatic): 1", stdout.getvalue())
            self.assertIn(f"wrote removal plan {plan_output}", stdout.getvalue())
            self.assertIn("final predicate confirmed 2 times", stdout.getvalue())

    def test_cli_reduces_capture_while_preserving_both_original_display_images(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            filter_source = """import json, pathlib, sys
operation, source, *rest = sys.argv[1:]
calls = json.loads((pathlib.Path(source) / 'calls.json').read_text())
if operation == 'inspect':
    print(json.dumps({'calls': calls, 'chunks': []}))
else:
    plan, output = map(pathlib.Path, rest)
    removed = {int(line.split()[1]) for line in plan.read_text().splitlines()[1:]}
    output.mkdir()
    (output / 'calls.json').write_text(json.dumps([call for call in calls if call['index'] not in removed]))
"""
            replay_source = """import json, pathlib, struct, sys
calls = json.loads((pathlib.Path(sys.argv[1]) / 'calls.json').read_text())
assert '--strict' in sys.argv and '--no-synthesize' in sys.argv
if not any(call['kind'] == 'display-buffer' for call in calls):
    raise SystemExit(0)
frames = pathlib.Path(sys.argv[sys.argv.index('--frames') + 1])
frames.mkdir()
reference = pathlib.Path(__file__).stem == 'baseline'
has_submit = any(call['kind'] == 'submit' for call in calls)
pixel = bytes((0 if reference else 255 if has_submit else 128, 0, 0, 255))
header = struct.pack('<2sIHHIIiiHHIIiiII', b'BM', 58, 0, 0, 54, 40, 1, 1, 1, 32, 0, 4, 0, 0, 0, 0)
(frames / 'replay-0.bmp').write_bytes(header + pixel)
"""
            arguments, _, replay, output = self.empty_cli(root, filter_source, replay_source)
            reference = root / "baseline.py"
            reference.write_bytes(replay.read_bytes())
            (root / "capture" / "calls.json").write_text(json.dumps([
                {"index": 0, "kind": "submit", "memory_group": None},
                {"index": 1, "kind": "flip", "memory_group": None},
                {"index": 2, "kind": "display-buffer", "memory_group": None},
            ]), encoding="utf-8")
            arguments = [*arguments[:-4], "--reference-replay", str(reference), "--match-display", "0"]
            stderr = io.StringIO()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(stderr):
                self.assertEqual(frame_capture_minimize.main(arguments), 0, stderr.getvalue())
            minimized = json.loads((output / "calls.json").read_text(encoding="utf-8"))
            self.assertEqual([call["kind"] for call in minimized], ["submit", "display-buffer"])
            self.assertIn("differs from the original output pair", stderr.getvalue())
            self.assertIn("did not produce display 0", stderr.getvalue())

    def test_cli_reports_a_non_ascii_output_path_as_utf8(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            arguments, _, _, output = self.empty_cli(root, output=root / "界" / "result")
            stdout = io.TextIOWrapper(io.BytesIO(), encoding="cp1252")
            stderr = io.StringIO()
            with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
                result = frame_capture_minimize.main(arguments)
                stdout.flush()
            self.assertEqual(result, 0, stderr.getvalue())
            self.assertIn(f"wrote {output};", stdout.buffer.getvalue().decode("utf-8"))

    def test_cli_refuses_to_reduce_when_the_baseline_does_not_match(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            capture = root / "capture"
            capture.mkdir()
            (capture / "capture.json").write_text(json.dumps({"calls": [], "chunks": []}), encoding="utf-8")
            capture_filter = root / "filter.py"
            capture_filter.write_text("""import json, pathlib, sys
command, source, *rest = sys.argv[1:]
data = json.loads((pathlib.Path(source) / 'capture.json').read_text())
if command == 'inspect':
    print(json.dumps(data))
""", encoding="utf-8")
            replay = root / "replay.py"
            replay.write_text("print('normal replay')\n", encoding="utf-8")
            output = root / "must-not-exist"
            arguments = ["--capture", str(capture), "--replay", str(replay), "--filter", str(capture_filter), "--output", str(output), "--expect-exit-code", "0", "--match-regex", "failure", "--confirm-runs", "2"]
            stdout = io.StringIO()
            stderr = io.StringIO()
            with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
                result = frame_capture_minimize.main(arguments)
            self.assertEqual(result, 1)
            self.assertFalse(output.exists())
            self.assertIn("baseline did not reproduce", stderr.getvalue())


    def test_output_exists_is_not_overwritten(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            output = root / "result"
            output.write_text("keep", encoding="utf-8")
            arguments, _, _, _ = self.empty_cli(root, output=output)
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                result = frame_capture_minimize.main(arguments)
            self.assertEqual(result, 2)
            self.assertEqual(output.read_text(encoding="utf-8"), "keep")

    def test_invalid_match_regex_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            arguments, _, _, output = self.empty_cli(root)
            arguments[arguments.index("failure")] = "["
            stderr = io.StringIO()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(stderr):
                result = frame_capture_minimize.main(arguments)
            self.assertEqual(result, 2)
            self.assertIn("invalid --match-regex", stderr.getvalue())
            self.assertFalse(output.exists())

    def test_overly_nested_match_regex_fails_before_replay(self):
        with tempfile.TemporaryDirectory() as directory:
            arguments, _, _, output = self.empty_cli(Path(directory))
            arguments[arguments.index("failure")] = "(" * 4000 + "failure" + ")" * 4000
            stderr = io.StringIO()
            with contextlib.redirect_stderr(stderr):
                self.assertEqual(frame_capture_minimize.main(arguments), 2)
            self.assertIn("invalid --match-regex", stderr.getvalue())
            self.assertFalse(output.exists())

    def test_inspection_rejects_invalid_json(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            bad_filter = "import sys\nprint('not json')\n"
            arguments, _, _, output = self.empty_cli(root, filter_source=bad_filter)
            stderr = io.StringIO()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(stderr):
                result = frame_capture_minimize.main(arguments)
            self.assertEqual(result, 2)
            self.assertIn("invalid inspection JSON", stderr.getvalue())
            self.assertFalse(output.exists())

    def test_inspection_rejects_duplicate_metadata_fields(self):
        for field, inspection in (
            ("calls", '{"calls": [], "calls": [], "chunks": []}'),
            ("kind", '{"calls": [{"index": 0, "kind": "end", "kind": "submit", "memory_group": null}], "chunks": []}'),
        ):
            with self.subTest(field=field), tempfile.TemporaryDirectory() as directory:
                arguments, _, _, _ = self.empty_cli(Path(directory), filter_source=f"print({inspection!r})\n")
                minimizer = frame_capture_minimize.Minimizer(frame_capture_minimize.parse_args(arguments), re.compile("failure"))
                with self.assertRaisesRegex(RuntimeError, f"duplicate JSON field: '{field}'"):
                    minimizer.inspect()

    def test_inspection_requires_json_object(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            arguments, _, _, output = self.empty_cli(root, filter_source="print('[]')\n")
            stderr = io.StringIO()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(stderr):
                result = frame_capture_minimize.main(arguments)
            self.assertEqual(result, 2)
            self.assertIn("must be a JSON object", stderr.getvalue())
            self.assertFalse(output.exists())

    def test_inspection_entries_require_objects_with_indexes_and_kinds(self):
        invalid_entries = ([None], [{"index": 0}], [{"index": -1, "kind": "submit"}], [{"index": True, "kind": "submit"}], [{"index": 0, "kind": 3}], [{"index": 2, "kind": "submit"}], [{"index": 0, "kind": "unexpected"}])
        for entries in invalid_entries:
            with self.subTest(entries=entries), self.assertRaises(RuntimeError):
                frame_capture_minimize.Minimizer.validate_entries(entries, "calls")

    def test_inspection_entries_accept_nonnegative_integer_indexes(self):
        calls = [{"index": 0, "kind": "submit", "memory_group": None}]
        self.assertIsNone(frame_capture_minimize.Minimizer.validate_entries(calls, "calls"))

    def test_inspection_entries_reject_duplicate_indexes(self):
        calls = [{"index": 0, "kind": "submit", "memory_group": None},
                 {"index": 0, "kind": "flip", "memory_group": None}]
        with self.assertRaisesRegex(RuntimeError, "duplicate index 0"):
            frame_capture_minimize.Minimizer.validate_entries(calls, "calls")

    def test_inspection_memory_entries_require_valid_groups(self):
        for entry in ({"index": 0, "kind": "memory"}, {"index": 0, "kind": "memory", "memory_group": -1}, {"index": 0, "kind": "memory", "memory_group": True}):
            with self.subTest(entry=entry), self.assertRaisesRegex(RuntimeError, "invalid memory group"):
                frame_capture_minimize.Minimizer.validate_entries([entry], "calls")

    def test_inspection_rejects_invalid_non_memory_groups_before_replay(self):
        for fields in ({}, {"memory_group": 3}):
            with self.subTest(fields=fields), tempfile.TemporaryDirectory() as directory:
                calls = [{"index": 0, "kind": "frame-start", **fields}]
                inspection = json.dumps({"calls": calls, "chunks": []})
                args, _, _, output = self.empty_cli(Path(directory), filter_source=f"print({inspection!r})\n")
                stderr = io.StringIO()
                with patch.object(frame_capture_minimize.Minimizer, "replay_once", return_value=(True, "matched")) as replay:
                    with contextlib.redirect_stderr(stderr):
                        self.assertEqual(frame_capture_minimize.main(args), 2)
                replay.assert_not_called()
                self.assertIn("capture inspection calls[0] has an invalid memory group", stderr.getvalue())
                self.assertFalse(output.exists())

    def test_inspection_chunks_require_valid_groups(self):
        for entry in ({"index": 0, "kind": "delta"}, {"index": 0, "kind": "range", "group": -1}, {"index": 0, "kind": "snapshot", "group": True}):
            with self.subTest(entry=entry), self.assertRaisesRegex(RuntimeError, "invalid group"):
                frame_capture_minimize.Minimizer.validate_entries([entry], "chunks")

    def test_inspection_requires_calls_list(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            arguments, _, _, _ = self.empty_cli(root, filter_source="print('{\"chunks\": []}')\n")
            stderr = io.StringIO()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(stderr):
                result = frame_capture_minimize.main(arguments)
            self.assertEqual(result, 2)
            self.assertIn("missing calls or chunks", stderr.getvalue())

    def test_inspection_requires_chunks_list(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            arguments, _, _, _ = self.empty_cli(root, filter_source="print('{\"calls\": []}')\n")
            stderr = io.StringIO()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(stderr):
                result = frame_capture_minimize.main(arguments)
            self.assertEqual(result, 2)
            self.assertIn("missing calls or chunks", stderr.getvalue())

    def test_inspection_reports_filter_stderr(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            script = "import sys\nprint('inspect failed', file=sys.stderr)\nraise SystemExit(8)\n"
            arguments, _, _, _ = self.empty_cli(root, filter_source=script)
            stderr = io.StringIO()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(stderr):
                result = frame_capture_minimize.main(arguments)
            self.assertEqual(result, 2)
            self.assertIn("inspect failed", stderr.getvalue())

    def test_baseline_requires_expected_exit_code(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            arguments, _, _, output = self.empty_cli(root, replay_source="print('failure')\nraise SystemExit(0)\n")
            stderr = io.StringIO()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(stderr):
                result = frame_capture_minimize.main(arguments)
            self.assertEqual(result, 1)
            self.assertIn("baseline did not reproduce", stderr.getvalue())
            self.assertFalse(output.exists())

    def test_baseline_matches_stderr(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            arguments, _, _, output = self.empty_cli(root, replay_source="import sys\nprint('failure', file=sys.stderr)\nraise SystemExit(7)\n")
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                result = frame_capture_minimize.main(arguments)
            self.assertEqual(result, 0)
            self.assertTrue(output.is_dir())

    def test_replay_timeout_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            replay = root / "slow.py"
            replay.write_text("import time\ntime.sleep(1)\n", encoding="utf-8")
            workdir = root / "run"
            workdir.mkdir()
            args = SimpleNamespace(filter="filter", replay=replay, capture=root / "capture", output=root / "output", replay_arg=[], replay_timeout=0.01, expect_exit_code=0)
            minimizer = frame_capture_minimize.Minimizer(args, re.compile("failure"))
            matched, detail = minimizer.replay_once(root / "capture", workdir)
            self.assertFalse(matched)
            self.assertIn("timed out", detail)

    def test_write_plan_sorts_indexes(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "plan"
            frame_capture_minimize.Minimizer.write_plan(path, {8, 2}, {9, 1})
            self.assertEqual(path.read_text(encoding="ascii"), "aps5-frame-filter 1\ncall 2\ncall 8\nchunk 1\nchunk 9\n")

    def test_chunk_reduction_keeps_deltas_for_retained_memory_calls(self):
        description = {
            "calls": [{"index": 0, "memory_group": 4}, {"index": 1, "memory_group": 4}],
            "chunks": [{"index": 0, "kind": "range", "group": 4}, {"index": 1, "kind": "delta", "group": 4}, {"index": 2, "kind": "snapshot", "group": 4}],
        }
        units, removed_groups = frame_capture_minimize.Minimizer.reducible_chunks(description, {0})
        self.assertEqual(units, [1, 2])
        self.assertEqual(removed_groups, set())

    def test_chunk_reduction_auto_removes_deltas_for_deleted_groups(self):
        description = {
            "calls": [{"index": 0, "memory_group": 4}],
            "chunks": [{"index": 0, "kind": "range", "group": 4}, {"index": 1, "kind": "delta", "group": 4}, {"index": 2, "kind": "snapshot", "group": 4}],
        }
        units, removed_groups = frame_capture_minimize.Minimizer.reducible_chunks(description, {0})
        self.assertEqual(units, [2])
        self.assertEqual(removed_groups, {4})

    def test_python_filter_command_uses_current_interpreter(self):
        self.assertEqual(frame_capture_minimize.Minimizer.command(Path("filter.py")), [sys.executable, "filter.py"])

    def test_nonexistent_temp_dir_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            arguments, _, _, _ = self.empty_cli(root)
            arguments.extend(["--temp-dir", str(root / "missing")])
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                frame_capture_minimize.parse_args(arguments)

    def test_predicate_enforces_trial_budget(self):
        args = SimpleNamespace(max_trials=0, filter="filter", replay="replay", capture="capture", output="output")
        minimizer = frame_capture_minimize.Minimizer(args, re.compile("failure"))
        with self.assertRaises(frame_capture_minimize.TrialLimitReached):
            minimizer.predicate(set(), set())

    def test_filter_apply_failure_is_reported(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            script = "import json, sys\nif sys.argv[1] == 'inspect': print('{\"calls\": [], \"chunks\": []}')\nelse: print('filter failed', file=sys.stderr); raise SystemExit(4)\n"
            arguments, _, _, output = self.empty_cli(root, filter_source=script)
            stderr = io.StringIO()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(stderr):
                result = frame_capture_minimize.main(arguments)
            self.assertEqual(result, 2)
            self.assertIn("filter failed", stderr.getvalue())
            self.assertFalse(output.exists())

    def test_partial_final_filter_failure_leaves_no_output_and_allows_retry(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            script = "import json, pathlib, sys\nif sys.argv[1] == 'inspect': print('{\"calls\": [], \"chunks\": []}')\nelse:\n p = pathlib.Path(sys.argv[-1]); p.mkdir(); (p/'partial').write_bytes(b'incomplete')\n print('final apply failed after writing', file=sys.stderr); raise SystemExit(4)\n"
            arguments, capture_filter, _, output = self.empty_cli(root, filter_source=script)
            source = root / "capture" / "source.bin"
            source.write_bytes(b"keep source capture")
            unrelated = root / "unrelated.asset"
            unrelated.write_bytes(b"keep unrelated")
            stderr = io.StringIO()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(stderr):
                result = frame_capture_minimize.main(arguments)
            self.assertEqual(result, 2)
            self.assertIn("final apply failed after writing", stderr.getvalue())
            self.assertFalse(output.exists())
            self.assertEqual(list(root.glob("aps5-frame-output-*")), [])
            self.assertEqual(source.read_bytes(), b"keep source capture")
            self.assertEqual(unrelated.read_bytes(), b"keep unrelated")
            capture_filter.write_text(script.replace("print('final apply failed after writing', file=sys.stderr); raise SystemExit(4)", "(p/'complete').write_bytes(b'complete')"), encoding="utf-8")
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(frame_capture_minimize.main(arguments), 0)
            self.assertEqual((output / "complete").read_bytes(), b"complete")
            self.assertEqual(list(root.glob("aps5-frame-output-*")), [])

    def test_final_filter_cannot_claim_a_foreign_output(self):
        for kind in ("empty-directory", "directory", "file"):
            with self.subTest(kind=kind), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                output = root / "result"
                foreign = ("foreign.write_bytes(b'owned elsewhere')" if kind == "file" else
                           "foreign.mkdir(exist_ok=True)" + ("; (foreign/'keep.txt').write_bytes(b'owned elsewhere')" if kind == "directory" else ""))
                script = ("import json, pathlib, sys\nif sys.argv[1] == 'inspect': print('{\"calls\": [], \"chunks\": []}')\nelse:\n"
                          " p = pathlib.Path(sys.argv[-1]); p.mkdir(); (p/'filtered').write_bytes(b'new capture')\n"
                          + " foreign = pathlib.Path(" + repr(str(output)) + "); " + foreign + "\n")
                arguments, _, _, _ = self.empty_cli(root, filter_source=script, output=output)
                with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                    self.assertEqual(frame_capture_minimize.main(arguments), 2)
                if kind == "file":
                    self.assertEqual(output.read_bytes(), b"owned elsewhere")
                elif kind == "directory":
                    self.assertEqual({path.name for path in output.iterdir()}, {"keep.txt"})
                    self.assertEqual((output / "keep.txt").read_bytes(), b"owned elsewhere")
                else:
                    self.assertEqual(list(output.iterdir()), [])
                self.assertEqual(list(root.glob("aps5-frame-output-*")), [])

    def test_failed_final_capture_publication_removes_owned_output(self):
        real_replace = Path.replace
        for after_rename in (False, True):
            with self.subTest(after_rename=after_rename), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                script = "import json, pathlib, sys\nif sys.argv[1] == 'inspect': print('{\"calls\": [], \"chunks\": []}')\nelse:\n p = pathlib.Path(sys.argv[-1]); p.mkdir(); (p/'complete').write_bytes(b'complete')\n"
                arguments, _, _, output = self.empty_cli(root, filter_source=script)

                def replace(source, target):
                    if Path(target) == output / "complete":
                        if after_rename:
                            real_replace(source, target)
                        raise OSError("capture publication blocked")
                    return real_replace(source, target)

                stderr = io.StringIO()
                with patch.object(Path, "replace", replace), contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(stderr):
                    self.assertEqual(frame_capture_minimize.main(arguments), 2)
                self.assertIn("capture publication blocked", stderr.getvalue())
                self.assertFalse(output.exists())
                self.assertEqual(list(root.glob("aps5-frame-output-*")), [])
                with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                    self.assertEqual(frame_capture_minimize.main(arguments), 0)
                self.assertEqual((output / "complete").read_bytes(), b"complete")

    def test_successful_filter_must_materialize_a_capture_directory(self):
        for body in ("pass", "pathlib.Path(sys.argv[-1]).write_bytes(b'not a capture directory')"):
            with self.subTest(body=body), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                script = ("import json, pathlib, sys\nif sys.argv[1] == 'inspect': print('{\"calls\": [], \"chunks\": []}')\nelse: " + body + "\n")
                arguments, _, _, output = self.empty_cli(root, filter_source=script)
                stderr = io.StringIO()
                with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(stderr):
                    self.assertEqual(frame_capture_minimize.main(arguments), 2)
                self.assertIn("did not create a capture directory", stderr.getvalue())
                self.assertFalse(output.exists())
                self.assertEqual(list(root.glob("aps5-frame-output-*")), [])

    def test_cli_creates_missing_output_parent(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            output = root / "new-parent" / "result"
            arguments, _, _, _ = self.empty_cli(root, output=output)
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                result = frame_capture_minimize.main(arguments)
            self.assertEqual(result, 0)
            self.assertTrue(output.is_dir())

    def test_error_does_not_remove_output_created_after_initial_check(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            arguments, _, _, output = self.empty_cli(root)

            def output_appears_during_inspection(minimizer):
                minimizer.output.mkdir()
                (minimizer.output / "keep.txt").write_text("owned elsewhere", encoding="utf-8")
                return {"calls": [], "chunks": []}

            with patch.object(frame_capture_minimize.Minimizer, "inspect", output_appears_during_inspection):
                with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                    result = frame_capture_minimize.main(arguments)

            self.assertEqual(result, 2)
            self.assertEqual((output / "keep.txt").read_text(encoding="utf-8"), "owned elsewhere")

    def test_baseline_and_final_confirmation_counts(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            counter = root / "runs"
            replay = "import pathlib, sys\np = pathlib.Path(sys.argv[2])\np.write_text(str(int(p.read_text()) + 1) if p.exists() else '1')\nprint('failure')\nraise SystemExit(7)\n"
            arguments, _, _, _ = self.empty_cli(root, replay_source=replay)
            arguments.extend(["--replay-arg", str(counter)])
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                result = frame_capture_minimize.main(arguments)
            self.assertEqual(result, 0)
            self.assertEqual(counter.read_text(encoding="utf-8"), "4")

    def test_summary_error_preserves_confirmed_capture(self):
        cases = ((OSError(errno.ENOSPC, "stdout full"), 2, "stdout full"),
                 (KeyboardInterrupt(), 130, "minimization interrupted"))
        for error, status, diagnostic in cases:
            with self.subTest(error=error), tempfile.TemporaryDirectory() as directory:
                arguments, capture_filter, _, output = self.empty_cli(Path(directory))
                with capture_filter.open("a", encoding="utf-8") as script:
                    script.write("    (target / 'capture.bin').write_bytes(b'confirmed')\n")
                stderr = io.StringIO()
                with patch.object(frame_capture_minimize, "write_stdout", side_effect=error), contextlib.redirect_stderr(stderr):
                    result = frame_capture_minimize.main(arguments)
                self.assertEqual(result, status)
                self.assertIn(diagnostic, stderr.getvalue())
                self.assertEqual((output / "capture.bin").read_bytes(), b"confirmed")

    def test_failed_final_confirmation_removes_output(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            replay = "import pathlib, sys\nif pathlib.Path(sys.argv[1]).name == 'result': print('normal') ; raise SystemExit(0)\nprint('failure')\nraise SystemExit(7)\n"
            arguments, _, _, output = self.empty_cli(root, replay_source=replay)
            plan_output = root / "result.plan"
            arguments.extend(["--plan-output", str(plan_output)])
            stderr = io.StringIO()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(stderr):
                result = frame_capture_minimize.main(arguments)
            self.assertEqual(result, 1)
            self.assertIn("final capture failed confirmation", stderr.getvalue())
            self.assertFalse(output.exists())
            self.assertFalse(plan_output.exists())

    def test_plan_output_does_not_overwrite_an_existing_file(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            arguments, _, _, output = self.empty_cli(root)
            plan_output = root / "existing.plan"
            plan_output.write_text("keep", encoding="ascii")
            arguments.extend(["--plan-output", str(plan_output)])
            stderr = io.StringIO()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(stderr):
                result = frame_capture_minimize.main(arguments)
            self.assertEqual(result, 2)
            self.assertIn("plan output already exists", stderr.getvalue())
            self.assertEqual(plan_output.read_text(encoding="ascii"), "keep")
            self.assertFalse(output.exists())

    def test_replay_arg_expands_trial_directory(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            replay = root / "replay.py"
            replay.write_text("import pathlib, sys\npathlib.Path(sys.argv[2], 'received').touch()\nprint('failure')\n", encoding="utf-8")
            workdir = root / "run"
            workdir.mkdir()
            args = SimpleNamespace(filter="filter", replay=replay, capture=root / "capture", output=root / "output", replay_arg=["{trial_dir}"], replay_timeout=2, expect_exit_code=0)
            minimizer = frame_capture_minimize.Minimizer(args, re.compile("failure"))
            matched, _ = minimizer.replay_once(root / "capture", workdir)
            self.assertTrue(matched)
            self.assertTrue((workdir / "received").exists())

    def test_zero_trial_limit_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            arguments, _, _, _ = self.empty_cli(root)
            arguments.extend(["--max-trials", "0"])
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                frame_capture_minimize.parse_args(arguments)

    def test_zero_replay_timeout_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            arguments, _, _, _ = self.empty_cli(root)
            arguments.extend(["--replay-timeout", "0"])
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                frame_capture_minimize.parse_args(arguments)

    def test_native_filter_command_is_the_path_alone(self):
        self.assertEqual(frame_capture_minimize.Minimizer.command(Path("filter")), [str(Path("filter"))])

    def test_minimize_without_units_is_complete_and_unchanged(self):
        minimizer = PredicateMinimizer([], [])
        result = minimizer.minimize([], set(), set(), True)
        self.assertEqual(result, ([], set(), set(), True))
        self.assertEqual(minimizer.trials, 0)

    def test_minimize_reports_incomplete_when_trial_budget_runs_out(self):
        args = SimpleNamespace(max_trials=0, filter="filter", replay="replay", capture="capture", output="output")
        minimizer = frame_capture_minimize.Minimizer(args, re.compile("failure"))
        stderr = io.StringIO()
        with contextlib.redirect_stderr(stderr):
            current, removed_calls, removed_chunks, complete = minimizer.minimize([0, 1, 2], set(), set(), True)
        self.assertEqual((current, removed_calls, removed_chunks, complete), ([0, 1, 2], set(), set(), False))
        self.assertIn("maximum trial count reached", stderr.getvalue())

    def test_reducible_chunks_excludes_ranges_and_keeps_deltas_of_retained_groups(self):
        description = {
            "calls": [
                {"index": 0, "memory_group": 1},
                {"index": 1, "memory_group": 2},
                {"index": 2, "memory_group": None},
            ],
            "chunks": [
                {"index": 0, "kind": "range", "group": 1},
                {"index": 1, "kind": "delta", "group": 1},
                {"index": 2, "kind": "delta", "group": 2},
                {"index": 3, "kind": "reference", "group": 2},
            ],
        }
        units, removed_groups = frame_capture_minimize.Minimizer.reducible_chunks(description, {1})
        self.assertEqual(units, [1, 3])
        self.assertEqual(removed_groups, {2})

class ClosedPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            arguments, _, _, _ = FrameCaptureMinimizeTests().empty_cli(Path(directory))
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            try:
                result = subprocess.run([sys.executable, str(Path(frame_capture_minimize.__file__)), *arguments],
                                        stdout=write_fd, stderr=subprocess.PIPE, timeout=60)
            finally:
                os.close(write_fd)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertNotIn(b"Traceback", result.stderr)
            self.assertNotIn(b"Exception ignored", result.stderr)

    def test_write_stdout_ignores_absent_stdout(self):
        original = frame_capture_minimize.sys.stdout
        try:
            frame_capture_minimize.sys.stdout = None
            frame_capture_minimize.write_stdout("output")
        finally:
            frame_capture_minimize.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = frame_capture_minimize.sys.stdout
        try:
            broken = BrokenPipe()
            frame_capture_minimize.sys.stdout = broken
            with patch.object(frame_capture_minimize.os, "open", side_effect=OSError(24, "too many open files")):
                frame_capture_minimize.write_stdout("output")
            self.assertIsNot(frame_capture_minimize.sys.stdout, broken)
            frame_capture_minimize.sys.stdout.flush()
        finally:
            frame_capture_minimize.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = frame_capture_minimize.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            frame_capture_minimize.sys.stdout = broken
            with patch.object(frame_capture_minimize.os, "open", return_value=devnull), \
                    patch.object(frame_capture_minimize.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                frame_capture_minimize.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(frame_capture_minimize.sys.stdout, broken)
            frame_capture_minimize.sys.stdout.flush()
        finally:
            frame_capture_minimize.sys.stdout = original


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--shard":
        if len(sys.argv) != 3 or "/" not in sys.argv[2]:
            print("usage: test_frame_capture_minimize.py --shard INDEX/COUNT", file=sys.stderr)
            raise SystemExit(2)
        try:
            shard_index, shard_count = (int(part) for part in sys.argv[2].split("/", 1))
            suite = frame_capture_minimize_test_shard(shard_index, shard_count)
        except ValueError as error:
            print(f"invalid shard: {error}", file=sys.stderr)
            raise SystemExit(2)
        result = unittest.TextTestRunner().run(suite)
        raise SystemExit(0 if result.wasSuccessful() else 1)
    unittest.main()
