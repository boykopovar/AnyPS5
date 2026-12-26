import contextlib
import io
import json
import os
import re
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pr_unchanged

MAIN = "m" * 40
OLD = "o" * 40
HEAD = "h" * 40


def node(number=7, base=MAIN, same=True, labels=(), merge=True, head=HEAD, parent_count=2, second_parent=None):
    data = {"number": number, "headRefOid": head,
            "labels": {"nodes": [{"name": name} for name in labels]}, "potentialMergeCommit": None}
    if merge:
        parents = [{"oid": base, "tree": {"oid": "t1" if same else "t2"}}]
        if parent_count > 1:
            parents.append({"oid": second_parent or head, "tree": {"oid": "t3"}})
        data["potentialMergeCommit"] = {"tree": {"oid": "t1"},
                                        "parents": {"nodes": parents}}
    return data


def page(nodes, more=False, cursor=None, head=MAIN):
    return {"data": {"repository": {"ref": {"target": {"oid": head, "tree": {"oid": "t9"}}},
                                    "pullRequests": {"pageInfo": {"hasNextPage": more, "endCursor": cursor}, "nodes": nodes}}}}


class Api:
    def __init__(self, nodes, files=(), blobs=None, comments=0, current_head=HEAD):
        self.pages = [page(nodes)]
        self.files = list(files)
        self.blobs = blobs or {}
        self.comments = comments
        self.current_head = current_head
        self.calls = []

    def __call__(self, *args, **kwargs):
        if args[:2] == ("api", "graphql"):
            query = args[3]
            if "pullRequests" in query:
                return json.dumps(self.pages.pop(0))
            if "pullRequest(number:" in query:
                return json.dumps({"data": {"repository": {"pullRequest": {"headRefOid": self.current_head}}}})
            fields = {}
            for alias, expression in re.findall(r'(\w+): object\(expression: ("(?:\\.|[^"\\])*")\)', query):
                folder = json.loads(expression).split(":", 1)[1]
                side = "base" if alias.startswith("b") else "main"
                entries = []
                for path in self.files:
                    parent, _, leaf = path.rpartition("/")
                    item = self.blobs.get((side, path), (33188, "blob", "same"))
                    if parent == folder and item is not None:
                        entries.append({"name": leaf, "mode": item[0], "type": item[1], "oid": item[2]})
                fields[alias] = {"entries": entries}
            return json.dumps({"data": {"repository": fields}})
        if args[:2] == ("api", "--paginate") and "/files" in args[2]:
            return json.dumps(self.files)
        if args[:2] == ("api", "--paginate") and "/comments" in args[2]:
            return str(self.comments)
        self.calls.append(args)
        return ""


class CandidateTests(unittest.TestCase):
    def test_a_test_merge_equal_to_its_base_is_a_candidate(self):
        self.assertEqual(pr_unchanged.candidate(node())["base"], MAIN)

    def test_a_test_merge_that_changes_files_is_not(self):
        self.assertIsNone(pr_unchanged.candidate(node(same=False))["base"])

    def test_no_test_merge_is_not(self):
        self.assertIsNone(pr_unchanged.candidate(node(merge=False))["base"])

    def test_a_merge_for_a_different_advertised_head_is_indeterminate(self):
        pr = pr_unchanged.candidate(node(second_parent="x" * 40))
        self.assertIsNone(pr["base"])
        self.assertFalse(pr["merge_head_matches"])
        self.assertIsNone(pr_unchanged.confirmed("o/r", MAIN, pr))

    def test_a_merge_without_exactly_two_parents_is_indeterminate(self):
        pr = pr_unchanged.candidate(node(parent_count=1))
        self.assertIsNone(pr["base"])
        self.assertFalse(pr["merge_head_matches"])

    def test_a_missing_number_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "positive integer number"):
            pr_unchanged.candidate({"labels": {"nodes": []}})

    def test_nonpositive_and_boolean_numbers_are_rejected(self):
        for number in (True, False, 0, -7, 7.0):
            with self.subTest(number=number), self.assertRaisesRegex(ValueError, "positive integer number"):
                pr_unchanged.candidate({"number": number, "labels": {"nodes": []}})

    def test_a_null_pull_request_node_is_rejected_contextually(self):
        with self.assertRaisesRegex(ValueError, "pull request node must be an object"):
            pr_unchanged.candidate(None)

    def test_malformed_nested_nodes_are_rejected_contextually(self):
        cases = (
            ({"number": 7, "labels": None, "potentialMergeCommit": None}, "pull request labels connection"),
            ({"number": 7, "labels": {"nodes": [None]}, "potentialMergeCommit": None}, "malformed label node"),
            ({"number": 7, "labels": {"nodes": []}, "potentialMergeCommit": {"tree": {"oid": "t"}, "parents": {"nodes": [None]}}}, "malformed first merge parent"),
        )
        for value, message in cases:
            with self.subTest(message=message), self.assertRaisesRegex(ValueError, message):
                pr_unchanged.candidate(value)


class ConfirmTests(unittest.TestCase):
    def confirm(self, base, files=("a.cpp",), blobs=None):
        api = Api([], files, blobs)
        with patch.object(pr_unchanged.pr_labels, "gh", api):
            return pr_unchanged.confirmed("o/r", MAIN, {"number": 7, "labels": set(), "base": base})

    def test_a_merge_tested_on_current_main_is_confirmed(self):
        self.assertTrue(self.confirm(MAIN))

    def test_an_older_merge_is_confirmed_when_its_files_did_not_change(self):
        self.assertTrue(self.confirm(OLD, ["a.cpp", "b.cpp"]))

    def test_an_older_merge_is_not_confirmed_when_a_file_changed(self):
        self.assertFalse(self.confirm(OLD, ["a.cpp", "src/b.cpp"], {("main", "src/b.cpp"): (33188, "blob", "new")}))

    def test_a_mode_change_alone_is_not_confirmed(self):
        self.assertFalse(self.confirm(OLD, ["tools/run.sh"], {("main", "tools/run.sh"): (33261, "blob", "same")}))

    def test_a_file_type_change_alone_is_not_confirmed(self):
        self.assertFalse(self.confirm(OLD, ["link"], {("base", "link"): (40960, "blob", "same")}))

    def test_a_missing_folder_counts_as_changed(self):
        api = Api([], ["gone/a.cpp"])
        real = api.__call__

        def fake(*args, **kwargs):
            if args[:2] == ("api", "graphql") and "pullRequests" not in args[3]:
                data = json.loads(real(*args))
                data["data"]["repository"]["m0"] = None
                return json.dumps(data)
            return real(*args)
        with patch.object(pr_unchanged.pr_labels, "gh", fake):
            self.assertFalse(pr_unchanged.unchanged_since("o/r", OLD, MAIN, ["gone/a.cpp"]))

    def test_a_file_added_since_counts_as_changed(self):
        api = Api([], ["a.cpp"])
        api.blobs = {("base", "a.cpp"): None}
        with patch.object(pr_unchanged.pr_labels, "gh", api):
            self.assertFalse(pr_unchanged.unchanged_since("o/r", OLD, MAIN, ["a.cpp"]))

    def test_too_many_files_is_not_confirmed(self):
        self.assertFalse(self.confirm(OLD, [f"f{n}" for n in range(pr_unchanged.MAX_FILES + 1)]))

    def test_no_files_is_not_confirmed(self):
        self.assertFalse(self.confirm(OLD, []))

    def test_paths_are_quoted_in_the_query(self):
        api = Api([], ['a "b".cpp'])
        with patch.object(pr_unchanged.pr_labels, "gh", api), patch.object(pr_unchanged, "graphql", wraps=pr_unchanged.graphql) as spy:
            pr_unchanged.unchanged_since("o/r", OLD, MAIN, ['a "b".cpp'])
        self.assertIn(json.dumps(OLD + ":"), spy.call_args[0][0])

    def test_folders_are_quoted_in_the_query(self):
        api = Api([], ['x "y"/a.cpp'])
        with patch.object(pr_unchanged.pr_labels, "gh", api), patch.object(pr_unchanged, "graphql", wraps=pr_unchanged.graphql) as spy:
            self.assertTrue(pr_unchanged.unchanged_since("o/r", OLD, MAIN, ['x "y"/a.cpp']))
        self.assertIn(json.dumps(OLD + ':x "y"'), spy.call_args[0][0])


class MainTests(unittest.TestCase):
    def run_main(self, api, argv=()):
        out, err = io.StringIO(), io.StringIO()
        with patch.object(pr_unchanged.pr_labels, "gh", api), patch.object(pr_unchanged.pr_labels, "repository", return_value="o/r"), \
                patch.object(pr_unchanged.time, "sleep"), contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            try:
                code = pr_unchanged.main(list(argv))
            except SystemExit as exit:
                code = exit.code
        return code, out.getvalue(), err.getvalue()

    def test_malformed_pull_request_nodes_fail_before_any_write(self):
        for item in (None, node(number=True), node(number=0), node(number=-7)):
            with self.subTest(item=item):
                api = Api([item])
                code, out, err = self.run_main(api)
                self.assertEqual(code, 2)
                self.assertEqual(out, "")
                self.assertIn("cannot read pull requests: pull request", err)
                self.assertEqual(api.calls, [])

    def test_a_confirmed_pull_request_is_labeled_and_commented_once(self):
        api = Api([node()])
        code, out, _ = self.run_main(api)
        self.assertEqual(code, 0)
        self.assertEqual(api.calls[0], ("pr", "edit", "7", "-R", "o/r", "--add-label", "already in main"))
        self.assertIn(pr_unchanged.MARKER, api.calls[1][-1])
        self.assertIn("Nothing is closed automatically", api.calls[1][-1])
        self.assertIn("changed #7: +already in main", out)

    def test_a_head_that_moves_before_a_positive_write_is_skipped(self):
        api = Api([node()], current_head="x" * 40)
        code, out, _ = self.run_main(api)
        self.assertEqual(code, 0)
        self.assertEqual(api.calls, [])
        self.assertIn("skipped #7: head changed after estimation", out)
        self.assertNotIn("changed #7: +already in main", out)

    def test_a_head_that_moves_before_a_missing_comment_is_skipped(self):
        api = Api([node(labels=["already in main"])], current_head="x" * 40)
        code, out, _ = self.run_main(api)
        self.assertEqual(code, 0)
        self.assertEqual(api.calls, [])
        self.assertIn("skipped #7: head changed after estimation", out)

    def test_a_head_mismatch_in_the_test_merge_does_not_remove_an_existing_label(self):
        api = Api([node(labels=["already in main"], second_parent="x" * 40)])
        code, out, _ = self.run_main(api)
        self.assertEqual(code, 0)
        self.assertEqual(api.calls, [])
        self.assertEqual(out, "")

    def test_no_second_comment(self):
        api = Api([node()], comments=1)
        self.run_main(api)
        self.assertEqual(api.calls, [("pr", "edit", "7", "-R", "o/r", "--add-label", "already in main")])

    def test_the_label_is_removed_when_merging_changes_main_again(self):
        api = Api([node(same=False, labels=["already in main"])])
        self.run_main(api)
        self.assertEqual(api.calls, [("pr", "edit", "7", "-R", "o/r", "--remove-label", "already in main")])

    def test_a_labeled_confirmed_pull_request_with_its_comment_is_left_alone(self):
        api = Api([node(labels=["already in main"])], comments=1)
        self.run_main(api)
        self.assertEqual(api.calls, [])

    def test_a_labeled_confirmed_pull_request_without_its_comment_gets_it(self):
        api = Api([node(labels=["already in main"])])
        self.run_main(api)
        self.assertEqual(len(api.calls), 1)
        self.assertIn(pr_unchanged.MARKER, api.calls[0][-1])

    def test_a_dry_run_reports_a_missing_comment_on_a_labeled_pull_request(self):
        api = Api([node(labels=["already in main"])])
        _, out, _ = self.run_main(api, ["--dry-run"])
        self.assertEqual(api.calls, [])
        self.assertIn("would comment on #7", out)

    def test_a_comment_stored_before_a_lost_response_is_not_posted_twice(self):
        api = Api([node()])
        posts = []
        stored = False

        def flaky(*args, **kwargs):
            nonlocal stored
            if args[:3] == ("api", "-X", "POST"):
                posts.append(kwargs.get("attempts"))
                stored = True
                raise pr_unchanged.subprocess.CalledProcessError(1, "gh", stderr="connection reset")
            if args[:2] == ("api", "--paginate") and "/comments" in args[2]:
                return "1" if stored else "0"
            return api(*args)

        code, out, err = self.run_main(flaky)
        self.assertEqual(code, 0)
        self.assertEqual(err, "")
        self.assertEqual(posts, [1])
        self.assertIn("commented on #7", out)

        api.pages = [page([node()])]
        code, _, _ = self.run_main(flaky)
        self.assertEqual(code, 0)
        self.assertEqual(posts, [1])

    def test_a_failed_comment_and_marker_lookup_report_both_errors(self):
        api = Api([node()])
        post_failed = False

        def failing(*args, **kwargs):
            nonlocal post_failed
            if args[:3] == ("api", "-X", "POST"):
                post_failed = True
                raise pr_unchanged.subprocess.CalledProcessError(1, "gh", stderr="POST connection reset")
            if post_failed and args[:2] == ("api", "--paginate") and "/comments" in args[2]:
                raise pr_unchanged.subprocess.CalledProcessError(1, "gh", stderr="GET unavailable")
            if args[:2] == ("api", "--paginate") and "/comments" in args[2]:
                return "0"
            return api(*args)

        code, _, err = self.run_main(failing)
        self.assertEqual(code, "1 pull requests not checked: #7")
        self.assertIn("POST connection reset", err)
        self.assertIn("GET unavailable", err)

    def test_a_failed_comment_is_retried_on_the_next_run(self):
        api = Api([node()])
        real = api.__call__

        def failing(*args, **kwargs):
            if args[:3] == ("api", "-X", "POST"):
                raise pr_unchanged.subprocess.CalledProcessError(1, "gh", stderr="HTTP 502")
            return real(*args)
        code, _, err = self.run_main(failing)
        self.assertIn("#7", code)
        self.assertEqual(api.calls, [("pr", "edit", "7", "-R", "o/r", "--add-label", "already in main")])
        retry = Api([node(labels=["already in main"])])
        self.run_main(retry)
        self.assertEqual(len(retry.calls), 1)
        self.assertIn(pr_unchanged.MARKER, retry.calls[0][-1])

    def test_a_dry_run_writes_nothing(self):
        api = Api([node()])
        _, out, _ = self.run_main(api, ["--dry-run"])
        self.assertEqual(api.calls, [])
        self.assertIn("would change #7", out)

    def test_nothing_is_ever_closed(self):
        api = Api([node(number=n) for n in range(1, 4)])
        self.run_main(api)
        self.assertFalse([call for call in api.calls if "close" in call])

    def test_failed_pull_requests_are_reported_and_the_rest_are_still_checked(self):
        api = Api([node(number=7), node(number=8), node(number=9)])
        real = api.__call__

        def flaky(*args, **kwargs):
            if args[:2] == ("api", "--paginate") and args[2] == "repos/o/r/issues/7/comments":
                raise pr_unchanged.subprocess.CalledProcessError(1, "gh", stderr="HTTP 502\n")
            if args[:2] == ("api", "--paginate") and args[2] == "repos/o/r/issues/8/comments":
                return "many"
            return real(*args)
        code, out, err = self.run_main(flaky)
        self.assertEqual(code, "2 pull requests not checked: #7, #8")
        self.assertIn("cannot check #7: HTTP 502\n", err)
        self.assertIn("cannot read #8: invalid literal for int() with base 10: 'many'\n", err)
        self.assertIn("changed #9: +already in main", out)
        self.assertIn("commented on #9", out)

    def test_gh_failure_while_reading_pull_requests_is_a_usage_error(self):
        def failing(*args, **kwargs):
            raise pr_unchanged.subprocess.CalledProcessError(1, "gh", stderr="HTTP 401: Bad credentials\n")
        code, out, err = self.run_main(failing)
        self.assertEqual(code, 2)
        self.assertEqual(out, "")
        self.assertIn("error: HTTP 401: Bad credentials\n", err)

    def test_graphql_errors_are_reported(self):
        def fake(*args, **kwargs):
            return json.dumps({"errors": [{"message": "boom"}]})
        code, _, err = self.run_main(fake)
        self.assertEqual(code, 2)
        self.assertIn("boom", err)

    def test_open_pages_reject_invalid_next_cursors_without_restarting(self):
        for cursor in (None, "", 17, []):
            with self.subTest(cursor=cursor):
                calls = []
                def fake(*args, **kwargs):
                    calls.append(kwargs)
                    if len(calls) > 2:
                        raise ValueError("fixture read budget exceeded")
                    return page([node(same=False)], True, cursor)["data"]
                with patch.object(pr_unchanged, "graphql", fake), self.assertRaisesRegex(ValueError, "no cursor"):
                    pr_unchanged.fetch("o/r")
                self.assertEqual(len(calls), 1)

    def test_open_page_cursors_must_advance(self):
        for cursors in (("repeat", "repeat"), ("first", "second", "first")):
            with self.subTest(cursors=cursors):
                calls = []
                def fake(*args, **kwargs):
                    calls.append(kwargs)
                    if len(calls) > len(cursors):
                        raise ValueError("fixture read budget exceeded")
                    return page([node(number=len(calls), same=False)], True, cursors[len(calls) - 1])["data"]
                with patch.object(pr_unchanged, "graphql", fake), self.assertRaisesRegex(ValueError, "did not advance"):
                    pr_unchanged.fetch("o/r")
                self.assertEqual(len(calls), len(cursors))

    def test_pages_are_followed(self):
        api = Api([])
        api.pages = [page([node(number=1, same=False)], True, "c1"), page([node(number=2, same=False)])]
        with patch.object(pr_unchanged.pr_labels, "gh", api):
            head, prs = pr_unchanged.fetch("o/r")
        self.assertEqual([pr["number"] for pr in prs], [1, 2])
        self.assertEqual(head, MAIN)

    def test_base_flag_queries_and_comments_against_anykyty(self):
        seen = []
        anykyty_head = "k" * 40
        api = Api([node(base=anykyty_head)])
        api.pages = [page([node(base=anykyty_head)], head=anykyty_head)]

        def capture(*args, **kwargs):
            if args[:2] == ("api", "graphql") and "pullRequests" in args[3]:
                seen.append(args)
            return api(*args)

        code, _, _ = self.run_main(capture, ["--base", "AnyKyty"])
        self.assertEqual(code, 0)
        self.assertIn("ref(qualifiedName: $baseRef)", seen[0][3])
        self.assertIn("baseRef=refs/heads/AnyKyty", seen[0])
        self.assertIn("baseRefName: $base", seen[0][3])
        self.assertIn("base=AnyKyty", seen[0])
        self.assertIn("not change `AnyKyty`", api.calls[1][-1])

    def test_main_change_restarts_listing_before_writing(self):
        api = Api([])
        api.pages = [page([node()], True, "next"), page([node(number=8)]),
                     page([node(number=9, base=OLD)], True, "next"), page([node(number=10, base=OLD)])]
        for data in api.pages[1:]:
            data["data"]["repository"]["ref"]["target"]["oid"] = OLD
        queries = []

        def fake(*args, **kwargs):
            if args[:2] == ("api", "graphql") and "pullRequests" in args[3]:
                queries.append(next((part for part in args if part.startswith("after=")), None))
            elif args[:2] == ("pr", "edit") or args[:3] == ("api", "-X", "POST"):
                self.assertEqual(api.pages, [])
            return api(*args)

        code, out, err = self.run_main(fake)
        self.assertEqual(code, 0)
        self.assertEqual(queries, [None, "after=next", None, "after=next"])
        self.assertEqual([call[2] for call in api.calls if call[:2] == ("pr", "edit")], ["9", "10"])
        self.assertIn("changed #9: +already in main", out)
        self.assertIn("retrying once", err)

    def test_repeated_main_changes_fail_without_writing(self):
        api = Api([])
        api.pages = [page([node()], True, "next"), page([node(number=8)]),
                     page([node(number=9)], True, "next"), page([node(number=10)])]
        for index in (1, 3):
            api.pages[index]["data"]["repository"]["ref"]["target"]["oid"] = OLD
        code, out, err = self.run_main(api)
        self.assertEqual(code, 2)
        self.assertEqual(api.pages, [])
        self.assertEqual(api.calls, [])
        self.assertEqual(out, "")
        self.assertEqual(err.count("retrying once"), 1)
        self.assertIn("cannot read pull requests: main changed", err)

    def test_invalid_pagination_is_not_retried(self):
        cases = [([page([node()], True)], "no cursor"),
                 ([page([node()], True, "next"), page([node()])], "appeared more than once"),
                 ([page([node()], True, "next"), page([node(number=8)], True, "next")], "did not advance")]
        for pages, message in cases:
            with self.subTest(message=message):
                api = Api([])
                api.pages = pages + [page([])]
                code, out, err = self.run_main(api)
                self.assertEqual(code, 2)
                self.assertEqual(len(api.pages), 1)
                self.assertEqual(api.calls, [])
                self.assertEqual(out, "")
                self.assertIn(message, err)
                self.assertNotIn("retrying", err)


class PaginationTests(unittest.TestCase):
    def test_fetch_rejects_inconsistent_pages_before_returning_candidates(self):
        for repeated in (False, True):
            with self.subTest(repeated=repeated):
                api = Api([])
                second = page([node(number=7 if repeated else 8)])
                if not repeated:
                    second["data"]["repository"]["ref"]["target"]["oid"] = OLD
                api.pages = [page([node()], more=True, cursor="next"), second]
                expected = "appeared more than once" if repeated else "main changed"
                with patch.object(pr_unchanged.pr_labels, "gh", api), self.assertRaisesRegex(ValueError, expected):
                    pr_unchanged.fetch("o/r")

    def test_pagination_cursor_returns_each_new_cursor_once(self):
        seen = set()
        self.assertEqual(pr_unchanged.pagination_cursor({'pageInfo': {'endCursor': 'c1'}}, seen, 'x'), 'c1')
        with self.assertRaisesRegex(ValueError, 'did not advance'):
            pr_unchanged.pagination_cursor({'pageInfo': {'endCursor': 'c1'}}, seen, 'x')
        with self.assertRaisesRegex(ValueError, 'has no cursor'):
            pr_unchanged.pagination_cursor({'pageInfo': {'endCursor': ''}}, set(), 'x')

    def test_listed_returns_nodes_and_refuses_other_shapes(self):
        self.assertEqual(pr_unchanged.listed({'nodes': [1, 2]}), [1, 2])
        with self.assertRaisesRegex(ValueError, 'expected a connection'):
            pr_unchanged.listed([])
class CommentTextTests(unittest.TestCase):
    def test_comment_starts_with_the_marker_and_names_the_base(self):
        base = 'a' * 40
        text = pr_unchanged.comment(base)
        self.assertTrue(text.startswith(pr_unchanged.MARKER))
        self.assertIn('at ' + 'a' * 10, text)
        self.assertIn('Nothing is closed automatically', text)
        anykyty = pr_unchanged.comment(base, "AnyKyty")
        self.assertIn("not change `AnyKyty`", anykyty)


class ClosedPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        api = Api([node()])
        read_fd, write_fd = os.pipe()
        os.close(read_fd)
        stream = os.fdopen(write_fd, "w", encoding="utf-8")
        errors = io.StringIO()
        try:
            with patch.object(pr_unchanged.pr_labels, "gh", api), \
                    patch.object(pr_unchanged.pr_labels, "repository", return_value="o/r"), \
                    patch.object(pr_unchanged.time, "sleep"), \
                    patch.object(sys, "stdout", stream), patch.object(sys, "stderr", errors):
                code = pr_unchanged.main(["--dry-run"])
            self.assertEqual(code, 0)
            self.assertEqual(errors.getvalue(), "")
        finally:
            stream.close()

    def test_write_stdout_ignores_absent_stdout(self):
        original = pr_unchanged.sys.stdout
        try:
            pr_unchanged.sys.stdout = None
            pr_unchanged.write_stdout("output")
        finally:
            pr_unchanged.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = pr_unchanged.sys.stdout
        try:
            broken = BrokenPipe()
            pr_unchanged.sys.stdout = broken
            with patch.object(pr_unchanged.os, "open", side_effect=OSError(24, "too many open files")):
                pr_unchanged.write_stdout("output")
            self.assertIsNot(pr_unchanged.sys.stdout, broken)
            pr_unchanged.sys.stdout.flush()
        finally:
            pr_unchanged.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = pr_unchanged.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            pr_unchanged.sys.stdout = broken
            with patch.object(pr_unchanged.os, "open", return_value=devnull), \
                    patch.object(pr_unchanged.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                pr_unchanged.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(pr_unchanged.sys.stdout, broken)
            pr_unchanged.sys.stdout.flush()
        finally:
            pr_unchanged.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
