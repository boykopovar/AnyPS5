import subprocess
import contextlib
import copy
from functools import lru_cache
import io
import json
import os
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pr_labels

SUMMARY = {
    "commit": "abc123", "dirty": False, "env": {"APS5_TRACE_FRAMES": "600:4"},
    "gpu": "GPU", "driver": "Driver 1", "os": "OS 1", "resolution": "1920x1080",
    "window": {"spec": "frames 600:4", "first_present": 600, "ms": 80.0}, "presents": 4,
    "frame_ms": {"p50": 20.0, "p90": 40.0, "p99": 40.0, "max": 40.0},
    "gpu_busy_ms_per_present": 5.0, "worker_busy_pct": {"queue worker 0x0": 50.0},
    "top_phases_ms_per_frame": {"Driver.Packet": 12.0, "Driver.Present": 2.0},
    "trace_dropped": False, "trace": "aps5-trace-abc123-7.json.gz",
}
TEMPLATE = ("- [ ] Unblocks: <!-- title ID and Game bring-up discussion, e.g. PPSA01325 #3232, or none -->\n"
            "- [ ] Depends on: none\n")


@lru_cache(maxsize=2)
def excessive_json_value(opening, closing):
    depth = sys.getrecursionlimit() + 64
    for _ in range(8):
        value = opening * depth + "0" + closing * depth
        try:
            json.loads(value)
        except RecursionError:
            return opening * (depth + 128) + "0" + closing * (depth + 128)
        depth *= 2
    raise AssertionError("JSON decoder accepted every bounded nesting probe")


def summary(commit):
    record = copy.deepcopy(SUMMARY)
    record["commit"] = commit
    return json.dumps(record)


def pr(title="fix: x", body="", labels=()):
    return {"number": 7, "title": title, "body": body, "labels": list(labels), "state": "open"}


class LabelPlanJsonTests(unittest.TestCase):
    def test_invalid_comment_marker_counts_fail_the_json_plan(self):
        data = {"number": 42, "title": "perf(core): reduce work", "body": "", "labels": [
            {"name": pr_labels.PERF_LABEL}, {"name": pr_labels.MISSING_LABEL}], "state": "open"}
        for response in ("", "-1", "0\nnope"):
            with self.subTest(response=response):
                def gh(*args):
                    if args == ("api", "repos/test/repo/pulls/42"):
                        return json.dumps(data)
                    if args[:2] == ("api", "--paginate"):
                        return response
                    raise AssertionError(args)
                output, errors = io.StringIO(), io.StringIO()
                with patch.object(pr_labels, "repository", return_value="test/repo"), patch.object(pr_labels, "gh", side_effect=gh), \
                        contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
                    self.assertEqual(pr_labels.main(["--pr", "42", "--dry-run", "--json"]), 1)
                plan = json.loads(output.getvalue())
                self.assertEqual(plan["failed"], [42])
                self.assertIn("error", plan["plans"][0])
                self.assertNotIn("comment_marker", plan["plans"][0])
                self.assertIn("cannot label #42", errors.getvalue())


    def test_marker_counts_on_separate_pages_suppress_a_repeat_comment(self):
        data = {"number": 42, "title": "perf(core): reduce work", "body": "", "labels": [
            {"name": pr_labels.PERF_LABEL}, {"name": pr_labels.MISSING_LABEL}], "state": "open"}
        def gh(*args):
            if args == ("api", "repos/test/repo/pulls/42"):
                return json.dumps(data)
            if args[:2] == ("api", "--paginate"):
                return "0\n1"
            raise AssertionError(args)
        output = io.StringIO()
        with patch.object(pr_labels, "repository", return_value="test/repo"), patch.object(pr_labels, "gh", side_effect=gh), \
                contextlib.redirect_stdout(output), contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(pr_labels.main(["--pr", "42", "--dry-run", "--json"]), 0)
        plan = json.loads(output.getvalue())
        self.assertEqual(plan["failed"], [])
        self.assertIsNone(plan["plans"][0]["comment_marker"])

    def test_batch_error_is_reported_and_later_items_continue(self):
        import subprocess
        records = [{"number": n, "title": "fix(core): example", "body": "", "labels": [], "state": "open"} for n in (1, 2)]
        def process(repo, pr, dry_run, comment):
            self.assertTrue(dry_run)
            self.assertFalse(comment)
            if pr["number"] == 1:
                raise subprocess.CalledProcessError(1, ["gh"], stderr="read failed")
            return set(), set(), False
        output = io.StringIO()
        with patch.object(pr_labels, "repository", return_value="test/repo"), patch.object(pr_labels, "gh", return_value=json.dumps(records)), patch.object(pr_labels, "process", side_effect=process) as run, contextlib.redirect_stdout(output), contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(pr_labels.main(["--all", "--dry-run", "--json"]), 1)
        data = json.loads(output.getvalue())
        self.assertEqual(data["failed"], [1])
        self.assertEqual(len(data["plans"]), 2)
        self.assertEqual(data["plans"][0]["error"], "read failed")
        self.assertEqual(run.call_count, 2)

    def test_nonpositive_pr_numbers_are_rejected_without_lookup(self):
        for number in ("0", "-2"):
            with self.subTest(number=number):
                errors = io.StringIO()
                with patch.object(pr_labels, "repository") as repo, patch.object(pr_labels, "gh") as gh, \
                        contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as raised:
                    pr_labels.main(["--pr", number, "--dry-run"])
                self.assertEqual(raised.exception.code, 2)
                self.assertIn("--pr must be positive", errors.getvalue())
                repo.assert_not_called()
                gh.assert_not_called()

    def test_base_with_pr_is_rejected_before_access(self):
        errors = io.StringIO()
        with patch.object(pr_labels, "repository") as repo, patch.object(pr_labels, "gh") as gh, \
                contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as raised:
            pr_labels.main(["--pr", "42", "--base", "main", "--dry-run"])
        self.assertEqual(raised.exception.code, 2)
        self.assertIn("--base is only used with --all", errors.getvalue())
        repo.assert_not_called()
        gh.assert_not_called()

    def test_json_requires_dry_run_before_any_access(self):
        with patch.object(pr_labels, "gh", side_effect=AssertionError("unexpected access")), contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
            pr_labels.main(["--pr", "42", "--json"])
        self.assertEqual(error.exception.code, 2)

    def test_plan_reads_only_and_records_comment(self):
        data = {"number": 42, "title": "perf(core): reduce work", "body": "", "labels": [], "state": "open"}
        calls = []
        def gh(*args):
            calls.append(args)
            if args == ("api", "repos/test/repo/pulls/42"):
                return json.dumps(data)
            if args[:2] == ("api", "--paginate"):
                return "0"
            raise AssertionError(args)
        output = io.StringIO()
        with patch.object(pr_labels, "repository", return_value="test/repo"), patch.object(pr_labels, "gh", side_effect=gh), contextlib.redirect_stdout(output):
            self.assertEqual(pr_labels.main(["--pr", "42", "--dry-run", "--json"]), 0)
        row = json.loads(output.getvalue())["plans"][0]
        self.assertEqual(row["add"], sorted([pr_labels.PERF_LABEL, pr_labels.MISSING_LABEL]))
        self.assertEqual(row["remove"], [])
        self.assertEqual(row["comment_marker"], pr_labels.MARKER)
        self.assertEqual(len(calls), 2)

    def test_unblocks_plan_only_reads_standalone_fields(self):
        bodies = (
            ("This describes Unblocks: PPSA01325 #3232", []),
            ("NotAnUnblocks: PPSA01325 #3232", []),
            ("> Unblocks: PPSA01325 #3232", []),
            ("    Unblocks: PPSA01325 #3232", []),
            ("Details\r\nUnblocks: PPSA01325 #3232", [pr_labels.UNBLOCKS_LABEL]),
            ("- Unblocks: PPSA01325 #3232", [pr_labels.UNBLOCKS_LABEL]),
        )
        for body, add in bodies:
            with self.subTest(body=body):
                output = io.StringIO()
                with patch.object(pr_labels, "repository", return_value="test/repo"), \
                        patch.object(pr_labels, "gh", return_value=json.dumps(pr(body=body))) as api, \
                        contextlib.redirect_stdout(output):
                    self.assertEqual(pr_labels.main(["--pr", "7", "--dry-run", "--json"]), 0)
                self.assertEqual(json.loads(output.getvalue())["plans"][0]["add"], add)
                api.assert_called_once_with("api", "repos/test/repo/pulls/7")

    def test_plan_rows_match_the_text_plan(self):
        body = "Unblocks: PPSA01325"
        records = [
            {"number": 11, "title": "fix(core): x", "body": "", "labels": [{"name": n} for n in ("perf numbers missing", "unblocks title", "perf", "bug")], "state": "open"},
            {"number": 12, "title": "perf(core): x", "body": body, "labels": [], "state": "open"},
            {"number": 13, "title": "fix(core): x", "body": "", "labels": [], "state": "open"},
        ]
        def gh(*args):
            if args[:2] == ("api", "--paginate") and "pulls?" in args[2]:
                return json.dumps(records)
            if args[:2] == ("api", "--paginate") and args[2] == "repos/test/repo/issues/42/comments":
                return "1"
            if args == ("api", "repos/test/repo/pulls/42"):
                return json.dumps(dict(records[1], number=42))
            if args[:2] == ("api", "--paginate"):
                raise subprocess.CalledProcessError(1, ["gh"], stderr="read failed")
            raise AssertionError(args)
        class Descending(set):
            def __iter__(self):
                return iter(sorted(set.__iter__(self), reverse=True))
        original = pr_labels.process
        def process(repo, pr, dry_run, comment):
            if pr["number"] == 13:
                raise subprocess.CalledProcessError(1, ["gh"], stderr="read failed")
            add, remove, post = original(repo, pr, dry_run, comment)
            return Descending(add), Descending(remove), post
        for argv, expected, code in (
            (["--all"], {"repository": "test/repo", "failed": [13], "plans": [
                {"number": 11, "add": [], "remove": sorted(pr_labels.MANAGED), "comment_marker": None},
                {"number": 12, "add": sorted(pr_labels.MANAGED), "remove": [], "comment_marker": None},
                {"number": 13, "error": "read failed"}]}, 1),
            (["--pr", "42"], {"repository": "test/repo", "failed": [], "plans": [
                {"number": 42, "add": sorted(pr_labels.MANAGED), "remove": [], "comment_marker": None}]}, 0),
        ):
            with self.subTest(argv=argv):
                output = io.StringIO()
                with patch.object(pr_labels, "repository", return_value="test/repo"), patch.object(pr_labels, "gh", side_effect=gh), patch.object(pr_labels, "process", side_effect=process), contextlib.redirect_stdout(output), contextlib.redirect_stderr(io.StringIO()):
                    self.assertEqual(pr_labels.main(argv + ["--dry-run", "--json"]), code)
                self.assertEqual(json.loads(output.getvalue()), expected)


class TitleIdTests(unittest.TestCase):
    def test_malformed_pr_records_are_rejected_before_any_writes(self):
        valid = {"number": 7, "title": "perf: x", "body": "", "labels": [], "state": "open"}
        invalid = [None, [], {}, {**valid, "number": True}, {**valid, "number": 0},
                   {**valid, "title": []}, {**valid, "body": 1}, {**valid, "state": []},
                   {**valid, "labels": None}, {**valid, "labels": ["perf"]},
                   {**valid, "labels": [{}]}, {**valid, "labels": [{"name": []}]}]
        for record in invalid:
            for arguments, response in ((["--pr", "7"], json.dumps(record)),
                                        (["--all"], json.dumps([valid]) + "\n" + json.dumps([record]))):
                with self.subTest(record=record, arguments=arguments), \
                        patch.object(pr_labels, "gh", return_value=response) as api, \
                        patch.dict(pr_labels.os.environ, {"GITHUB_REPOSITORY": "fixture/repo"}), \
                        contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()) as errors:
                    with self.assertRaises(SystemExit) as raised:
                        pr_labels.main(arguments)
                    self.assertEqual(raised.exception.code, 2)
                    self.assertIn("cannot read pull requests", errors.getvalue())
                    self.assertNotIn("Traceback", errors.getvalue())
                    api.assert_called_once()

    def test_forms(self):
        cases = [
            (TEMPLATE, set()),
            ("- [x] Unblocks: PPSA01325 #3232\n", {"PPSA01325"}),
            ("- [ ] Unblocks: **PPSA01325 #3232, CUSA12345 #1**", {"PPSA01325", "CUSA12345"}),
            ("- [ ] Unblocks: none\nSeen on PPSA01325.\n", set()),
            ("- [x] Unblocks: none by itself; foundation for PPSA27836 in #6570\n", set()),
            ("- [x] Unblocks: None (PPSA03912 #5146 is already in game; this is a speedup)\n", set()),
            ("- [x] Unblocks: PPSA01325 #3232 (none of the others)\n", {"PPSA01325"}),
            ("- [ ] Unblocks:\n  - PPSA01325 #3232\n  - PPSA00001\n- [ ] Depends on: none\n", {"PPSA01325", "PPSA00001"}),
            ("- [ ] Unblocks:\n- [ ] Depends on: PPSA01325\n", set()),
            ("- [ ] Unblocks: <!-- PPSA01325 -->\n", set()),
            ("- [x] Unblocks: PPSA01325_00 #3232\n", {"PPSA01325"}),
            ("- [x] Unblocks: PPSA013250, XPPSA01325\n", set()),
            ("", set()),
        ]
        for body, expected in cases:
            with self.subTest(body=body):
                self.assertEqual(pr_labels.title_ids(body), expected)

    def test_checklist_unblocks_wins_over_an_earlier_prose_line(self):
        body = "### Tested\nUnblocks: none in this change.\n### Checklist\n- [x] Unblocks: PPSA01325 #3232\n"
        self.assertEqual(pr_labels.title_ids(body), {"PPSA01325"})

    def test_examples_in_fenced_blocks_cannot_add_or_hide_unblocks(self):
        cases = [
            ("```markdown\n- [x] Unblocks: PPSA01325 #3232\n```\n- [x] Unblocks: none\n", set()),
            ("~~~text\n- [x] Unblocks: none\n~~~\n- [x] Unblocks: PPSA01325 #3232\n", {"PPSA01325"}),
            ("  ````text\r\n```\r\nUnblocks: PPSA00001\r\n~~~~\r\n  `````\r\nUnblocks: PPSA01325",
             {"PPSA01325"}),
            ("~~~text\n~~~ not a closer\nUnblocks: PPSA00001\n~~~  \t\nUnblocks: PPSA01325", {"PPSA01325"}),
            ("~~~text\nUnblocks: PPSA01325 #3232", set()),
            ("- [x] Unblocks: none\n```text\nUnblocks: PPSA01325\n```\n", set()),
        ]
        for body, expected in cases:
            with self.subTest(body=body):
                self.assertEqual(pr_labels.title_ids(body), expected)


    def test_fenced_html_delimiters_cannot_hide_a_real_unblocks_field(self):
        body = ("```markdown\n<!--\n```\n"
                "- [x] Unblocks: PPSA01325 #3232\n"
                "```markdown\n-->\n```")
        self.assertEqual(pr_labels.title_ids(body), {"PPSA01325"})


    def test_fences_inside_comments_are_ignored_with_crlf_lines(self):
        body = "<!--\r\n```markdown\r\nUnblocks: PPSA00001 #1\r\n-->\r\n- [x] Unblocks: PPSA01325 #3232\r\n"
        self.assertEqual(pr_labels.title_ids(body), {"PPSA01325"})

    def test_fenced_example_does_not_join_checklist_bullets_across_it(self):
        body = "- [x] Unblocks: PPSA01325\n```\n- PPSA00001\n```\n- PPSA00002\n"
        self.assertEqual(pr_labels.title_ids(body), {"PPSA01325"})

    def test_commented_and_escaped_fences_do_not_hide_prose(self):
        body = "<!--\n```markdown\n-->\n\\```markdown\nUnblocks: PPSA01325"
        self.assertEqual(pr_labels.title_ids(body), {"PPSA01325"})

    def test_checklist_continuation_bullets_are_read(self):
        cases = [
            ("- [x] Unblocks: titles below\n  - PPSA01325 #3232\n- [x] Depends on: none\n", {"PPSA01325"}),
            ("- [x] Unblocks: PPSA01325 #3232\n  - PPSA04609 #4000\n- [x] GPUs tested: n/a\n", {"PPSA01325", "PPSA04609"}),
            ("Unblocks: none in this change.\n### Checklist\n- [x] Unblocks:\n  - PPSA01325 #3232\n", {"PPSA01325"}),
        ]
        for body, expected in cases:
            with self.subTest(body=body):
                self.assertEqual(pr_labels.title_ids(body), expected)

    def test_none_body(self):
        self.assertEqual(pr_labels.title_ids(None), set())


class PerfTests(unittest.TestCase):
    def test_titles(self):
        for title, expected in [("perf(agc): x", True), ("perf: x", True), ("perf!: x", True), ("perf(agc)!: x", True),
                                ("fix(perf): x", False), ("feat: perf", False), ("performance: x", False)]:
            with self.subTest(title=title):
                self.assertEqual(pr_labels.is_perf(title), expected)


class NumbersTests(unittest.TestCase):
    def test_different_capture_contexts_do_not_satisfy_a_perf_report(self):
        first = json.loads(summary("a"))
        changes = (
            ("gpu", "other GPU"),
            ("driver", "other driver"),
            ("os", "other OS"),
            ("resolution", "2560x1440"),
            ("cpu", "other CPU"),
            ("title_id", "PPSA00001"),
            ("window", {"spec": "frames 601:4", "first_present": 601, "ms": 80.0}),
            ("env", {"APS5_TRACE_FRAMES": "601:4"}),
        )
        for field, value in changes:
            with self.subTest(field=field):
                second = json.loads(summary("b"))
                second[field] = value
                body = json.dumps(first) + "\n" + json.dumps(second)
                self.assertFalse(pr_labels.has_numbers(body))
                self.assertEqual(pr_labels.labels_for(pr("perf(agc): compare", body)),
                                 ({"perf", "perf numbers missing"}, set()))

    def test_matching_context_from_distinct_commits_still_counts(self):
        first = json.loads(summary("a"))
        second = json.loads(summary("b"))
        first["title_id"] = second["title_id"] = "PPSA00001"
        first["cpu"] = second["cpu"] = "CPU"
        body = json.dumps(first) + "\n" + json.dumps(second)
        self.assertTrue(pr_labels.has_numbers(body))
        self.assertEqual(pr_labels.labels_for(pr("perf(agc): compare", body,
                                                  ["perf", "perf numbers missing"])),
                         (set(), {"perf numbers missing"}))

    def test_periodic_summary_rows_of_two_runs_count(self):
        env = {"APS5_DUMP_FRAMES": "20", "APS5_DUMP_FRAMES_EVERY": "100", "APS5_TRACE_SUMMARY_EVERY": "10"}
        first = json.loads(summary("9ca3cec82242"))
        first.update(env=env, window={"spec": "summary_every 10", "first_present": 2932, "ms": 10006.512}, presents=172,
                     frame_ms={"p50": 58.35, "p90": 60.27, "p99": 61.917, "max": 62.587}, gpu_busy_ms_per_present=46.55)
        second = json.loads(summary("cc25449add3d"))
        second.update(env=env, window={"spec": "summary_every 10", "first_present": 2992, "ms": 10019.394}, presents=176,
                      frame_ms={"p50": 56.966, "p90": 58.68, "p99": 61.146, "max": 61.276}, gpu_busy_ms_per_present=45.613)
        for record in (first, second):
            record["trace"] = ""
        body = json.dumps(first) + "\n" + json.dumps(second)
        self.assertTrue(pr_labels.has_numbers(body))
        self.assertEqual(pr_labels.labels_for(pr("perf(agc): compare", body, ["perf", "perf numbers missing"])),
                         (set(), {"perf numbers missing"}))
        second["window"]["spec"] = "summary_every 30"
        self.assertFalse(pr_labels.has_numbers(json.dumps(first) + "\n" + json.dumps(second)))

    def test_counts(self):
        cases = [
            ("", False),
            (summary("a"), False),
            (summary("a") + "\n" + summary("b"), True),
            ("before\n" + summary("a") + "\nafter\n" + summary("b") + "\n", True),
            (summary("a") + "\n" + summary("a"), False),
            (summary("a") + "\n{not json", False),
            ("{}\n{}", False),
            ("```json\n" + json.dumps(json.loads(summary("a")), indent=2) + "\n```\n```json\n" + summary("b") + "\n```", True),
            ("~~~json\n" + json.dumps(json.loads(summary("a")), indent=2) + "\n~~~\n~~~json\n" + summary("b") + "\n~~~", True),
            ("<!-- " + summary("a") + " -->\n" + summary("b"), False),
            (summary("a") + "\r\n" + summary("b") + "\r\n", True),
            (summary("a") + "\n{" + "[" * 100000 + "\n" + summary("b"), True),
            (summary("a") + '\n{"x": ' + excessive_json_value("[", "]") + "}\n" + summary("b"), True),
            (summary("a") + '\n{"x": ' + excessive_json_value('{"x":', "}") + "}\n" + summary("b"), True),
        ]
        for body, expected in cases:
            with self.subTest(body=body[:40]):
                self.assertEqual(pr_labels.has_numbers(body), expected)

    def test_invalid_summary_not_counted(self):
        broken = json.loads(summary("b"))
        broken["presents"] = 0
        self.assertFalse(pr_labels.has_numbers(summary("a") + "\n" + json.dumps(broken)))

    def test_a_graphics_track_count_beyond_the_float_range_is_not_counted(self):
        for name in ("Graphics.RenderPass", "Graphics.Barrier.Layout", "Graphics.Copy.bytes"):
            with self.subTest(name=name):
                first, second = json.loads(summary("a")), json.loads(summary("b"))
                first["graphics_track"] = {name: 1}
                second["graphics_track"] = {name: 10 ** 400}
                self.assertFalse(pr_labels.has_numbers(json.dumps(first) + "\n" + json.dumps(second)))
                second["graphics_track"] = {name: 2}
                self.assertTrue(pr_labels.has_numbers(json.dumps(first) + "\n" + json.dumps(second)))


class LabelTests(unittest.TestCase):
    def test_tooling_perf_is_labeled_without_asking_for_a_capture(self):
        for title in ("perf(tools): x", "perf(ci): x", "perf(build): x", "perf(Tools): x", "perf( tools ): x",
                      "perf(tools, ci): x", "perf(build,ci): x", "perf(build, ci, tools)!: x"):
            with self.subTest(title=title):
                self.assertEqual(pr_labels.labels_for(pr(title, TEMPLATE)), ({"perf"}, set()))

    def test_runtime_perf_still_needs_a_capture(self):
        for title in ("perf: x", "perf!: x", "perf(agc): x", "perf(libc): x", "perf(toolsy): x",
                      "perf(tools, agc): x", "perf(tools, ): x", "perf(, ci): x"):
            with self.subTest(title=title):
                self.assertEqual(pr_labels.labels_for(pr(title, TEMPLATE)), ({"perf", "perf numbers missing"}, set()))

    def test_tooling_perf_drops_an_earlier_missing_label(self):
        self.assertEqual(pr_labels.labels_for(pr("perf(tools): x", TEMPLATE, ["perf", "perf numbers missing"])),
                         (set(), {"perf numbers missing"}))

    def test_labels(self):
        self.assertEqual(pr_labels.labels_for(pr()), (set(), set()))
        self.assertEqual(pr_labels.labels_for(pr("perf: x", TEMPLATE)), ({"perf", "perf numbers missing"}, set()))
        both = TEMPLATE + summary("a") + "\n" + summary("b")
        self.assertEqual(pr_labels.labels_for(pr("perf: x", both, ["perf", "perf numbers missing"])), (set(), {"perf numbers missing"}))
        self.assertEqual(pr_labels.labels_for(pr("fix: x", "Unblocks: PPSA01325", ["perf", "other"])), ({"unblocks title"}, {"perf"}))
        self.assertEqual(pr_labels.labels_for(pr("fix: x", "Unblocks: none", ["unblocks title", "other"])), (set(), {"unblocks title"}))


class ProcessTests(unittest.TestCase):
    def run_process(self, pull, comments=0, dry_run=False, comment=True):
        calls = []

        def fake(*args, **kwargs):
            calls.append(args)
            return ""

        with patch.object(pr_labels, "gh", side_effect=fake), patch.object(pr_labels, "commented", return_value=comments) as counted:
            result = pr_labels.process("o/r", pull, dry_run, comment)
        self.comment_lookups = counted.call_count
        return result, calls

    def test_backfill_labels_without_commenting(self):
        result, calls = self.run_process(pr("perf: x", TEMPLATE), comment=False)
        self.assertEqual(result, ({"perf", "perf numbers missing"}, set(), False))
        self.assertEqual(calls, [("pr", "edit", "7", "-R", "o/r", "--add-label", "perf,perf numbers missing")])
        self.assertEqual(self.comment_lookups, 0)

    def test_no_edit_when_labels_match(self):
        result, calls = self.run_process(pr("perf: x", TEMPLATE, ["perf", "perf numbers missing"]), comments=1)
        self.assertEqual(result, (set(), set(), False))
        self.assertEqual(calls, [])

    def test_edit_and_single_comment(self):
        result, calls = self.run_process(pr("perf: x", TEMPLATE))
        self.assertEqual(result, ({"perf", "perf numbers missing"}, set(), True))
        self.assertEqual(calls[0], ("pr", "edit", "7", "-R", "o/r", "--add-label", "perf,perf numbers missing"))
        self.assertIn("-f", calls[1])
        self.assertIn(pr_labels.MARKER, calls[1][-1])
        self.assertEqual(len(calls), 2)

    def test_comment_not_posted_twice(self):
        result, calls = self.run_process(pr("perf: x", TEMPLATE, ["perf", "perf numbers missing"]), comments=1)
        self.assertFalse(result[2])
        result, calls = self.run_process(pr("perf: x", TEMPLATE), comments=1)
        self.assertEqual(len(calls), 1)

    def test_comment_restored_for_labeled_pr_without_one(self):
        result, calls = self.run_process(pr("perf: x", TEMPLATE, ["perf", "perf numbers missing"]))
        self.assertTrue(result[2])
        self.assertEqual(len(calls), 1)

    def test_numbers_present_removes_label_keeps_comment(self):
        body = summary("a") + "\n" + summary("b")
        result, calls = self.run_process(pr("perf: x", body, ["perf", "perf numbers missing"]), comments=1)
        self.assertEqual(result, (set(), {"perf numbers missing"}, False))
        self.assertEqual(calls, [("pr", "edit", "7", "-R", "o/r", "--remove-label", "perf numbers missing")])

    def test_dry_run_writes_nothing(self):
        result, calls = self.run_process(pr("perf: x", TEMPLATE), dry_run=True)
        self.assertEqual(result[2], True)
        self.assertEqual(calls, [])

    def test_closed_pull_request_ignored(self):
        pull = pr("perf: x", TEMPLATE)
        pull["state"] = "closed"
        self.assertEqual(self.run_process(pull)[1], [])


class MainTests(unittest.TestCase):
    def test_missing_github_cli_reports_a_setup_error_without_traceback(self):
        output = io.StringIO()
        with patch.dict(pr_labels.os.environ, {"GITHUB_REPOSITORY": "owner/project"}):
            with patch.object(subprocess, "run", side_effect=FileNotFoundError(2, "No such file or directory", "gh")):
                with contextlib.redirect_stderr(output), self.assertRaises(SystemExit) as raised:
                    pr_labels.main(["--pr", "7", "--dry-run"])
        self.assertEqual(raised.exception.code, 2)
        self.assertIn("GitHub CLI 'gh' is required on PATH", output.getvalue())
        self.assertNotIn("Traceback", output.getvalue())

    def test_invalid_pages_fail_before_any_label_or_comment_write(self):
        valid = json.dumps([{"number": 7, "title": "perf: example", "body": "", "labels": [], "state": "open"}])
        for response in ("", " \r\n", "{", "{}", valid + "\n{", "[" * 2000):
            with self.subTest(response=response[:20]):
                calls = []

                def api(*arguments):
                    calls.append(arguments)
                    self.assertEqual(arguments[:2], ("api", "--paginate"))
                    return response

                errors = io.StringIO()
                with patch.object(pr_labels, "gh", side_effect=api), \
                        patch.dict(pr_labels.os.environ, {"GITHUB_REPOSITORY": "fixture/repo"}), \
                        contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(errors):
                    with self.assertRaises(SystemExit) as raised:
                        pr_labels.main(["--all"])
                self.assertEqual(raised.exception.code, 2)
                self.assertIn("cannot read pull requests", errors.getvalue())
                self.assertNotIn("Traceback", errors.getvalue())
                self.assertEqual(len(calls), 1)

    def test_legitimate_empty_arrays_remain_successful(self):
        for response in ("[]", " []\n[] \n"):
            with self.subTest(response=response), patch.object(pr_labels, "gh", return_value=response) as api, \
                    patch.dict(pr_labels.os.environ, {"GITHUB_REPOSITORY": "fixture/repo"}):
                self.assertEqual(pr_labels.main(["--all", "--dry-run"]), 0)
                api.assert_called_once()

    def test_failed_pull_request_does_not_stop_the_others(self):
        listed = [{"number": number, "title": "perf: x", "body": "", "labels": [], "state": "open"} for number in (1, 2)]
        edited = []

        def fake(*args):
            if args[0] == "api":
                return json.dumps(listed)
            edited.append(args[2])
            if args[2] == "1":
                raise pr_labels.subprocess.CalledProcessError(1, "gh", stderr="HTTP 403")
            return ""

        with patch.object(pr_labels, "gh", side_effect=fake), patch.object(pr_labels, "WRITE_PAUSE", 0), \
                patch.dict(pr_labels.os.environ, {"GITHUB_REPOSITORY": "o/r"}):
            with self.assertRaises(SystemExit) as raised:
                pr_labels.main(["--all"])
        self.assertEqual(edited, ["1", "2"])
        self.assertIn("#1", str(raised.exception.code))

    def test_main_handles_called_process_error_when_fetching_pr(self):
        def fake(*args):
            raise pr_labels.subprocess.CalledProcessError(1, "gh", stderr="PR not found")

        with patch.object(pr_labels, "gh", side_effect=fake), \
                patch.dict(pr_labels.os.environ, {"GITHUB_REPOSITORY": "o/r"}), \
                contextlib.redirect_stderr(io.StringIO()):
            with self.assertRaises(SystemExit) as raised:
                pr_labels.main(["--pr", "999"])
        self.assertEqual(raised.exception.code, 2)

    def test_main_reconfigures_streams(self):
        class Stream:
            def __init__(self):
                self.encoding = None
                self.errors = None

            def reconfigure(self, encoding=None, errors=None):
                self.encoding = encoding
                self.errors = errors

            def write(self, text):
                pass

            def flush(self):
                pass

        out, err = Stream(), Stream()
        with patch.object(pr_labels.sys, "stdout", out), patch.object(pr_labels.sys, "stderr", err):
            try:
                pr_labels.main([])
            except SystemExit:
                pass
        self.assertEqual(out.encoding, "utf-8")
        self.assertEqual(out.errors, "backslashreplace")
        self.assertEqual(err.encoding, "utf-8")
        self.assertEqual(err.errors, "backslashreplace")

    def test_gh_retries_on_transient_error_and_succeeds(self):
        calls = []

        def fake_run(cmd, **kwargs):
            calls.append(cmd)
            if len(calls) == 1:
                return subprocess.CompletedProcess(cmd, 1, stdout="", stderr="HTTP 502: Bad Gateway")
            return subprocess.CompletedProcess(cmd, 0, stdout="success\n", stderr="")

        with patch.object(pr_labels.subprocess, "run", side_effect=fake_run), \
                patch.object(pr_labels.time, "sleep") as sleep_mock:
            result = pr_labels.gh("test", delay=0.01)
        self.assertEqual(result, "success\n")
        self.assertEqual(len(calls), 2)
        sleep_mock.assert_called_once_with(0.01)


    def test_gh_retries_on_explicit_status_marker(self):
        failed = subprocess.CompletedProcess([], 1, stdout="", stderr="status: 503")
        success = subprocess.CompletedProcess([], 0, stdout="success\n", stderr="")
        with patch.object(pr_labels.subprocess, "run", side_effect=[failed, success]) as run, \
                patch.object(pr_labels.time, "sleep") as sleep_mock:
            self.assertEqual(pr_labels.gh("test", delay=0.01), "success\n")
        self.assertEqual(run.call_count, 2)
        sleep_mock.assert_called_once_with(0.01)

    def test_gh_retries_broken_responses_and_connection_timeouts(self):
        for message in ("stream error: stream ID 1; CANCEL; received from peer", "unexpected EOF",
                        "connectex: A connection attempt failed because the connected party "
                        "did not properly respond after a period of time",
                        'Post "https://api.github.com/graphql": dial tcp 192.0.2.1:443: i/o timeout',
                        'wsarecv: An existing connection was forcibly closed by the remote host.',
                        'wsarecv: An established connection was aborted by the software in your host machine.'):
            with self.subTest(message=message):
                failed = subprocess.CompletedProcess([], 1, stdout="", stderr=message)
                success = subprocess.CompletedProcess([], 0, stdout="success\n", stderr="")
                with patch.object(pr_labels.subprocess, "run", side_effect=[failed, success]) as run, \
                        patch.object(pr_labels.time, "sleep") as sleep_mock:
                    self.assertEqual(pr_labels.gh("api", "repos/owner/repo/pulls", delay=0.01), "success\n")
                self.assertEqual(run.call_count, 2)
                sleep_mock.assert_called_once_with(0.01)

    def test_gh_fails_immediately_on_non_transient_error(self):
        calls = []

        def fake_run(cmd, **kwargs):
            calls.append(cmd)
            return subprocess.CompletedProcess(cmd, 1, stdout="", stderr="HTTP 404: Not Found for /repos/owner/repo/pulls/15003")

        with patch.object(pr_labels.subprocess, "run", side_effect=fake_run), \
                patch.object(pr_labels.time, "sleep") as sleep_mock:
            with self.assertRaises(subprocess.CalledProcessError):
                pr_labels.gh("test", delay=0.01)
        self.assertEqual(len(calls), 1)
        sleep_mock.assert_not_called()

    def test_gh_raises_called_process_error_on_retry_exhaustion(self):
        calls = []

        def fake_run(cmd, **kwargs):
            calls.append(cmd)
            return subprocess.CompletedProcess(cmd, 1, stdout="", stderr="HTTP 503: Service Unavailable")

        with patch.object(pr_labels.subprocess, "run", side_effect=fake_run), \
                patch.object(pr_labels.time, "sleep") as sleep_mock:
            with self.assertRaises(subprocess.CalledProcessError):
                pr_labels.gh("test", attempts=3, delay=0.01)
        self.assertEqual(len(calls), 3)
        self.assertEqual(sleep_mock.call_count, 2)


class AmbiguousSummaryTests(unittest.TestCase):
    def test_duplicate_summary_fields_do_not_count_as_capture_evidence(self):
        for needle, replacement in (
            ('"commit": "b"', '"commit": "a", "commit": "b"'),
            ('"p50": 20.0', '"p50": 999.0, "p50": 20.0'),
            ('"trace_dropped": false', '"trace_dropped": true, "trace_dropped": false'),
        ):
            with self.subTest(field=needle):
                ambiguous = summary("b").replace(needle, replacement)
                self.assertNotEqual(ambiguous, summary("b"))
                body = summary("a") + "\n" + ambiguous
                self.assertFalse(pr_labels.has_numbers(body))
                add, remove = pr_labels.labels_for(pr("perf(core): example", body))
                self.assertIn(pr_labels.MISSING_LABEL, add)
                self.assertNotIn(pr_labels.MISSING_LABEL, remove)

    def test_unique_fields_and_independent_valid_records_still_count(self):
        self.assertTrue(pr_labels.has_numbers(summary("a") + "\n" + summary("b")))
        self.assertFalse(pr_labels.has_numbers(summary("a") + "\n" + summary("a")))
        ambiguous = summary("c").replace('"p50": 20.0', '"p50": 999.0, "p50": 20.0')
        self.assertTrue(pr_labels.has_numbers(summary("a") + "\n" + ambiguous + "\n" + summary("b")))


class CommentAndScopeTests(unittest.TestCase):
    def test_strip_comments_removes_html_comments_and_keeps_the_rest(self):
        self.assertEqual(pr_labels.strip_comments('a<!-- x -->b'), 'ab')
        self.assertEqual(pr_labels.strip_comments(None), '')

    def test_needs_capture_follows_the_performance_scope(self):
        self.assertTrue(pr_labels.needs_capture('perf(libc): speed up'))
        self.assertFalse(pr_labels.needs_capture('perf(tools): x'))
        self.assertFalse(pr_labels.needs_capture('fix: x'))
class PageDecodeTests(unittest.TestCase):
    def test_decode_pages_joins_consecutive_pages(self):
        self.assertEqual(pr_labels.decode_pages('[1]\n[2]'), [1, 2])

    def test_decode_pages_refuses_output_with_no_pages(self):
        with self.assertRaisesRegex(Exception, 'no JSON pages'):
            pr_labels.decode_pages('  ')


class DefaultBaseBranchTests(unittest.TestCase):
    def test_blank_explicit_base_is_rejected_before_repository_lookup(self):
        for base in ("", "   ", "\t"):
            with self.subTest(base=base):
                errors = io.StringIO()
                with patch.object(pr_labels, "repository") as repository, patch.object(pr_labels, "gh") as gh, \
                        contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as raised:
                    pr_labels.main(["--all", "--base", base, "--dry-run"])
                self.assertEqual(raised.exception.code, 2)
                self.assertIn("--base must not be empty", errors.getvalue())
                repository.assert_not_called()
                gh.assert_not_called()


    def test_explicit_slash_base_is_trimmed_and_url_encoded(self):
        calls = []
        def fake_gh(*args):
            calls.append(args)
            return "[]"
        with patch.object(pr_labels, "repository", return_value="example/repo"), patch.object(pr_labels, "gh", side_effect=fake_gh), \
                contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(pr_labels.main(["--all", "--base", " release/next ", "--dry-run", "--json"]), 0)
        self.assertEqual(calls, [("api", "--paginate", "repos/example/repo/pulls?state=open&base=release%2Fnext&per_page=100")])


    def test_explicit_base_overrides_default_branch(self):
        calls = []

        def fake_gh(*args):
            calls.append(args)
            return "[]"

        output = io.StringIO()
        with patch.object(pr_labels, "repository", return_value="example/repo"), \
                patch.object(pr_labels, "gh", side_effect=fake_gh), \
                contextlib.redirect_stdout(output):
            self.assertEqual(pr_labels.main(["--all", "--base", "release", "--dry-run", "--json"]), 0)
        self.assertEqual(calls, [("api", "--paginate", "repos/example/repo/pulls?state=open&base=release&per_page=100")])

    def test_default_base_branch_uses_env_or_remote_head(self):
        with patch.dict(pr_labels.os.environ, {"PR_LABELS_BASE": "refs/heads/release"}, clear=False):
            self.assertEqual(pr_labels.default_base_branch(), "release")
        clean_env = {k: v for k, v in pr_labels.os.environ.items() if k not in ("PR_LABELS_BASE", "GITHUB_BASE_REF")}
        with patch.dict(pr_labels.os.environ, clean_env, clear=True):
            with patch.object(pr_labels.subprocess, "run", return_value=subprocess.CompletedProcess(["git"], 0, stdout="refs/remotes/origin/release\n", stderr="")):
                self.assertEqual(pr_labels.default_base_branch(), "release")

    def test_default_base_branch_falls_back_to_main(self):
        clean_env = {k: v for k, v in pr_labels.os.environ.items() if k not in ("PR_LABELS_BASE", "GITHUB_BASE_REF")}
        with patch.dict(pr_labels.os.environ, clean_env, clear=True):
            with patch.object(pr_labels.subprocess, "run", return_value=subprocess.CompletedProcess(["git"], 1, stdout="", stderr="")):
                self.assertEqual(pr_labels.default_base_branch(), "main")
            with patch.object(pr_labels.subprocess, "run", side_effect=FileNotFoundError("git")):
                self.assertEqual(pr_labels.default_base_branch(), "main")

    def test_default_base_branch_matches_target_repository_remote(self):
        clean_env = {k: v for k, v in pr_labels.os.environ.items() if k not in ("PR_LABELS_BASE", "GITHUB_BASE_REF")}

        def fake_run(cmd, **kwargs):
            if cmd[:2] == ["git", "remote"] and len(cmd) == 2:
                return subprocess.CompletedProcess(cmd, 0, stdout="origin\nupstream\n", stderr="")
            if cmd[:3] == ["git", "remote", "get-url"]:
                urls = {
                    "origin": "https://github.com/owner/fork.git\n",
                    "upstream": "git@github.com:other/repo.git\n",
                }
                return subprocess.CompletedProcess(cmd, 0, stdout=urls[cmd[3]], stderr="")
            if cmd[:3] == ["git", "ls-remote", "--symref"]:
                return subprocess.CompletedProcess(cmd, 1, stdout="", stderr="")
            if cmd[:3] == ["git", "symbolic-ref", "--quiet"]:
                refs = {
                    "refs/remotes/origin/HEAD": "refs/remotes/origin/main\n",
                    "refs/remotes/upstream/HEAD": "refs/remotes/upstream/release\n",
                }
                return subprocess.CompletedProcess(cmd, 0, stdout=refs[cmd[3]], stderr="")
            raise AssertionError(f"unexpected git command: {cmd}")

        with patch.dict(pr_labels.os.environ, clean_env, clear=True), \
                patch.object(pr_labels.subprocess, "run", side_effect=fake_run):
            self.assertEqual(pr_labels.default_base_branch("owner/fork"), "main")
            self.assertEqual(pr_labels.default_base_branch("other/repo"), "release")
            self.assertEqual(pr_labels.default_base_branch("unmatched/repo"), "main")

    def test_default_base_branch_prefers_advertised_remote_head_and_handles_missing_git(self):
        clean_env = {k: v for k, v in pr_labels.os.environ.items() if k not in ("PR_LABELS_BASE", "GITHUB_BASE_REF")}

        def fake_run(cmd, **kwargs):
            if cmd[:2] == ["git", "remote"] and len(cmd) == 2:
                return subprocess.CompletedProcess(cmd, 0, stdout="origin\n", stderr="")
            if cmd[:3] == ["git", "remote", "get-url"]:
                return subprocess.CompletedProcess(cmd, 0, stdout="ssh://git@github.com:22/owner/fork.git\n", stderr="")
            if cmd[:3] == ["git", "ls-remote", "--symref"]:
                self.assertEqual(kwargs.get("timeout"), pr_labels.REMOTE_HEAD_TIMEOUT)
                return subprocess.CompletedProcess(cmd, 0, stdout="ref: refs/heads/trunk\tHEAD\nabcd\tHEAD\n", stderr="")
            raise AssertionError(f"unexpected git command: {cmd}")

        def timeout_run(cmd, **_kwargs):
            if cmd[:2] == ["git", "remote"] and len(cmd) == 2:
                return subprocess.CompletedProcess(cmd, 0, stdout="origin\n", stderr="")
            if cmd[:3] == ["git", "remote", "get-url"]:
                return subprocess.CompletedProcess(cmd, 0, stdout="ssh://git@github.com:22/owner/fork.git\n", stderr="")
            if cmd[:3] == ["git", "ls-remote", "--symref"]:
                raise subprocess.TimeoutExpired(cmd, pr_labels.REMOTE_HEAD_TIMEOUT)
            if cmd[:3] == ["git", "symbolic-ref", "--quiet"]:
                return subprocess.CompletedProcess(cmd, 0, stdout="refs/remotes/origin/cached\n", stderr="")
            raise AssertionError(f"unexpected git command: {cmd}")

        with patch.dict(pr_labels.os.environ, clean_env, clear=True):
            with patch.object(pr_labels.subprocess, "run", side_effect=fake_run):
                self.assertEqual(pr_labels.default_base_branch("owner/fork"), "trunk")
            with patch.object(pr_labels.subprocess, "run", side_effect=timeout_run):
                self.assertEqual(pr_labels.default_base_branch("owner/fork"), "cached")
            with patch.object(pr_labels.subprocess, "run", side_effect=FileNotFoundError("git")):
                self.assertEqual(pr_labels.default_base_branch("owner/fork"), "main")

    def test_advertised_remote_head_uses_file_backed_stdout_without_pipes(self):
        def fake_run(cmd, **kwargs):
            self.assertNotIn("capture_output", kwargs)
            self.assertIs(kwargs.get("stdin"), subprocess.DEVNULL)
            self.assertIs(kwargs.get("stderr"), subprocess.DEVNULL)
            stdout_file = kwargs.get("stdout")
            self.assertIsNotNone(stdout_file)
            self.assertNotEqual(stdout_file, subprocess.PIPE)
            stdout_file.fileno()
            stdout_file.write(b"ref: refs/heads/release\tHEAD\n1234\tHEAD\n")
            return subprocess.CompletedProcess(cmd, 0, stdout=None, stderr=None)

        with patch.object(pr_labels.subprocess, "run", side_effect=fake_run):
            self.assertEqual(pr_labels._advertised_remote_head_branch("origin"), "release")


class ClosedPipeTests(unittest.TestCase):
    def run_closed(self, argv):
        data = {"number": 42, "title": "perf(core): reduce work", "body": "", "labels": [], "state": "open"}

        def gh(*args):
            if args == ("api", "repos/test/repo/pulls/42"):
                return json.dumps(data)
            if args[:2] == ("api", "--paginate"):
                return "0"
            raise AssertionError(args)

        read_fd, write_fd = os.pipe()
        os.close(read_fd)
        stream = os.fdopen(write_fd, "w", encoding="utf-8")
        errors = io.StringIO()
        try:
            with patch.object(pr_labels, "repository", return_value="test/repo"), \
                    patch.object(pr_labels, "gh", side_effect=gh), \
                    patch.object(sys, "stdout", stream), patch.object(sys, "stderr", errors):
                code = pr_labels.main(list(argv))
            return code, errors.getvalue()
        finally:
            stream.close()

    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        for argv in (["--pr", "42", "--dry-run"], ["--pr", "42", "--dry-run", "--json"]):
            with self.subTest(argv=argv):
                code, errors = self.run_closed(argv)
                self.assertEqual(code, 0)
                self.assertEqual(errors, "")

    def test_write_stdout_ignores_absent_stdout(self):
        original = pr_labels.sys.stdout
        try:
            pr_labels.sys.stdout = None
            pr_labels.write_stdout("output")
        finally:
            pr_labels.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = pr_labels.sys.stdout
        try:
            broken = BrokenPipe()
            pr_labels.sys.stdout = broken
            with patch.object(pr_labels.os, "open", side_effect=OSError(24, "too many open files")):
                pr_labels.write_stdout("output")
            self.assertIsNot(pr_labels.sys.stdout, broken)
            pr_labels.sys.stdout.flush()
        finally:
            pr_labels.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = pr_labels.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            pr_labels.sys.stdout = broken
            with patch.object(pr_labels.os, "open", return_value=devnull), \
                    patch.object(pr_labels.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                pr_labels.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(pr_labels.sys.stdout, broken)
            pr_labels.sys.stdout.flush()
        finally:
            pr_labels.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
