import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from unittest.mock import patch
from urllib.parse import parse_qs, unquote, urlsplit

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pr_overlap

PR_OVERLAP_TEST_SHARDS = 4


def iter_test_cases(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from iter_test_cases(test)
        else:
            yield test


def discovered_test_cases():
    suite = unittest.defaultTestLoader.loadTestsFromModule(sys.modules[__name__])
    return sorted(iter_test_cases(suite), key=lambda test: test.id())


def pr_overlap_test_shard(shard, shard_count=PR_OVERLAP_TEST_SHARDS):
    if shard_count <= 0 or shard < 0 or shard >= shard_count:
        raise ValueError("shard index must be within the shard count")
    tests = discovered_test_cases()
    return unittest.TestSuite(test for index, test in enumerate(tests) if index % shard_count == shard)


class TestShardTests(unittest.TestCase):
    def test_shards_discover_each_case_once(self):
        discovered = [test.id() for test in discovered_test_cases()]
        sharded = [test.id() for shard in range(PR_OVERLAP_TEST_SHARDS)
                   for test in iter_test_cases(pr_overlap_test_shard(shard))]
        self.assertEqual(sorted(sharded), sorted(discovered))
        self.assertEqual(len(sharded), len(set(sharded)))
        self.assertTrue(all(len(list(iter_test_cases(pr_overlap_test_shard(shard)))) > 0
                            for shard in range(PR_OVERLAP_TEST_SHARDS)))


class OpenPullRequestsTests(unittest.TestCase):
    def assertRequests(self, requested, *phases):
        self.assertEqual(len(requested), sum(map(len, phases)), requested)
        offset = 0
        for phase in phases:
            self.assertCountEqual(requested[offset:offset + len(phase)], phase, requested)
            offset += len(phase)

    def test_collects_pull_requests_beyond_the_previous_limit(self):
        pull_requests = [
            {"number": number, "user": {"login": f"author{number}"},
             "head": {"sha": f"sha{number}", "ref": f"branch{number}"}, "body": None}
            for number in range(1, 202)
        ]
        pull_requests[-1]["body"] = "Depends on: #12\n- #34\n"

        def response(*args):
            if args[0] == "api":
                return json.dumps(pull_requests)
            limit = int(args[args.index("-L") + 1])
            return json.dumps([
                {"number": pr["number"], "author": pr["user"], "headRefOid": pr["head"]["sha"],
                 "body": pr["body"]} for pr in pull_requests[:limit]
            ])

        with patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                patch.object(pr_overlap, "gh", side_effect=response):
            found = pr_overlap.open_prs("main")
        self.assertEqual(set(found), set(range(1, 202)))
        self.assertEqual(found[201], {
            "ref": "refs/pr/201", "sha": "sha201", "branch": "branch201", "author": "author201", "title": "",
            "depends": {12, 34}, "fixes": set(),
        })
        self.assertEqual(found[1]["depends"], set())

    def test_base_branch_is_encoded_in_the_paginated_request(self):
        with patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                patch.object(pr_overlap, "gh", return_value="[]") as gh:
            self.assertEqual(pr_overlap.open_prs("topic/one&two"), {})
        gh.assert_called_once_with(
            "api", "--include",
            "repos/owner/project/pulls?state=open&base=topic%2Fone%26two&sort=created&direction=asc&per_page=100&page=1",
        )

    def test_new_pull_request_does_not_shift_requests_between_parallel_pages(self):
        def page(url):
            parameters = parse_qs(urlsplit(url).query)
            number = int(parameters["page"][0])
            visible_count = 251 if number == 2 else 250
            numbers = list(range(1, visible_count + 1))
            if parameters.get("direction") != ["asc"]:
                numbers.reverse()
            first = (number - 1) * 100
            rows = [{"number": item, "user": {"login": "author"},
                     "head": {"sha": f"sha{item}", "ref": f"branch{item}"}, "body": None}
                    for item in numbers[first:first + 100]]
            return ('Link: <https://api.github.com/pulls?page=3>; rel="last"' if number == 1 else "",
                    json.dumps(rows))

        with patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                patch.object(pr_overlap, "page", side_effect=page):
            found = pr_overlap.open_prs("main")
        self.assertEqual(set(found), set(range(1, 251)))

    def test_duplicate_pull_requests_fail_the_check(self):
        rows = [{"number": number, "user": {"login": "author"},
                 "head": {"sha": f"sha{number}", "ref": f"branch{number}"}, "body": None}
                for number in range(1, 101)]
        first = ('Link: <https://api.github.com/pulls?page=2>; rel="last"', json.dumps(rows))
        second = ("", json.dumps([rows[6]]))
        with patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                patch.object(pr_overlap, "page", side_effect=[first, second, first] * 2) as page:
            with self.assertRaisesRegex(ValueError, "duplicate pull request #7"):
                pr_overlap.open_prs("main")
        self.assertEqual(page.call_count, 6)

    def test_closing_first_pull_request_does_not_skip_pull_request_101(self):
        requested = []

        def page(url):
            number = int(parse_qs(urlsplit(url).query)["page"][0])
            opened = range(2 if requested else 1, 251)
            requested.append(number)
            first = (number - 1) * 100
            rows = [{"number": item, "user": {"login": "author"},
                     "head": {"sha": f"sha{item}", "ref": f"branch{item}"}, "body": None}
                    for item in opened[first:first + 100]]
            return ('Link: <https://api.github.com/pulls?page=3>; rel="last"' if number == 1 else "",
                    json.dumps(rows))

        with patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                patch.object(pr_overlap, "page", side_effect=page):
            found = pr_overlap.open_prs("main")
        self.assertEqual(set(found), set(range(2, 251)))
        self.assertRequests(requested, [1], [3], [1, 2], [1], [3], [1, 2], [1, 2, 3])

    def test_pull_request_reopened_during_the_scan_does_not_hide_another(self):
        requested = []

        def page(url):
            number = int(parse_qs(urlsplit(url).query)["page"][0])
            opened = [item for item in range(1, 252) if item != 150 or len(requested) >= 2]
            requested.append(number)
            first = (number - 1) * 100
            rows = [{"number": item, "user": {"login": "author"},
                     "head": {"sha": f"sha{item}", "ref": f"branch{item}"}, "body": None}
                    for item in opened[first:first + 100]]
            return ('Link: <https://api.github.com/pulls?page=3>; rel="last"' if number == 1 else "",
                    json.dumps(rows))

        with patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                patch.object(pr_overlap, "page", side_effect=page):
            found = pr_overlap.open_prs("main")
        self.assertRequests(requested, [1], [3], [1, 2], [1, 2, 3], [1], [3], [1, 2], [1, 2, 3])
        self.assertEqual(set(found), set(range(1, 252)))

    def test_pull_request_opened_during_verification_is_not_a_missing_one(self):
        requested = []

        def page(url):
            number = int(parse_qs(urlsplit(url).query)["page"][0])
            opened = list(range(1, 251)) + ([251] if len(requested) >= 4 else [])
            requested.append(number)
            first = (number - 1) * 100
            rows = [{"number": item, "user": {"login": "author"},
                     "head": {"sha": f"sha{item}", "ref": f"branch{item}"}, "body": None}
                    for item in opened[first:first + 100]]
            return ('Link: <https://api.github.com/pulls?page=3>; rel="last"' if number == 1 else "",
                    json.dumps(rows))

        with patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                patch.object(pr_overlap, "page", side_effect=page):
            found = pr_overlap.open_prs("main")
        self.assertRequests(requested, [1], [3], [1, 2], [1, 2, 3])
        self.assertEqual(set(found), set(range(1, 251)))

    def test_single_page_preserves_author_head_and_dependencies(self):
        pull_requests = [{"number": 7, "user": {"login": "contributor"}, "head": {"sha": "head-sha", "ref": "contrib/topic"},
                          "body": "Depends on: none\nUnrelated issue #42"}]
        with patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                patch.object(pr_overlap, "gh", return_value=json.dumps(pull_requests)):
            found = pr_overlap.open_prs("main")
        self.assertEqual(found, {
            7: {"ref": "refs/pr/7", "sha": "head-sha", "branch": "contrib/topic", "author": "contributor", "title": "",
                "depends": set(), "fixes": set()},
        })

    def test_collects_concatenated_json_pages_from_paginated_gh_output(self):
        pull_requests = [
            {"number": number, "user": {"login": f"author{number}"},
             "head": {"sha": f"sha{number}", "ref": f"branch{number}"}, "body": None}
            for number in range(1, 4)
        ]
        pages = [pull_requests[:2], pull_requests[2:]]
        output = "\n".join(json.dumps(page) for page in pages)

        with patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                patch.object(pr_overlap, "gh", return_value=output):
            found = pr_overlap.open_prs("main")

        self.assertEqual(set(found), {1, 2, 3})
        self.assertEqual(found[3]["sha"], "sha3")

    def test_rejects_empty_paginated_output(self):
        with patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                patch.object(pr_overlap, "gh", return_value="  \n"):
            with self.assertRaisesRegex(ValueError, "returned no JSON pages"):
                pr_overlap.open_prs("main")


class ClashDiffReadTests(unittest.TestCase):
    def test_each_side_diff_is_read_once(self):
        a = {"tree": "ta", "files": {"f.cpp"}, "added": set()}
        b = {"tree": "tb", "files": {"f.cpp"}, "added": set()}
        diffs = {"ta": "@@ -1 +1 @@\n-a\n+b\n@@ -5 +5 @@\n-c\n+d\n@@ -9 +9 @@\n-e\n+f\n",
                 "tb": "@@ -2 +2 @@\n-g\n+h\n"}
        calls = []

        def fake_git(*args):
            calls.append(args)
            return diffs[args[4]]

        with patch.object(pr_overlap, "git", side_effect=fake_git):
            self.assertEqual(pr_overlap.clashes(a, b, "f.cpp"), [(1, 2)])
        self.assertEqual(len(calls), 2)


class TopInsertTests(unittest.TestCase):
    def test_top_of_file_insertions_clash_on_line_one(self):
        pr = {"tree": "t", "files": {"f.cpp"}, "added": set()}
        with patch.object(pr_overlap, "git", return_value="@@ -0,0 +1 @@\n+x\n"):
            self.assertEqual(pr_overlap.hunks(pr, "f.cpp"), [(1, 1)])
            self.assertEqual(pr_overlap.clashes(pr, pr, "f.cpp"), [(1, 1)])

    def test_top_of_file_span_links_to_line_one(self):
        self.assertEqual(pr_overlap.spans({"f.cpp": [(1, 1)]}, "https://x/blob/sha"),
                         "`f.cpp` [L1](https://x/blob/sha/f.cpp#L1)")

    def test_ordinary_hunk_is_unchanged(self):
        pr = {"tree": "t"}
        with patch.object(pr_overlap, "git", return_value="@@ -3,2 +3,2 @@\n-a\n-b\n+c\n+d\n"):
            self.assertEqual(pr_overlap.hunks(pr, "f.cpp"), [(3, 4)])


class FetchTests(unittest.TestCase):
    def test_fetches_parent_commits_with_an_unavailable_submodule(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / "source"
            dependency = root / "dependency"
            consumer = root / "consumer"

            def run(where, *args):
                return subprocess.run(
                    ["git", "-c", "user.name=Overlap Test", "-c", "user.email=test@example.com",
                     "-c", "protocol.file.allow=always", *args],
                    cwd=where, capture_output=True, text=True, check=True, encoding="utf-8",
                ).stdout.strip()

            for repository in (source, dependency):
                run(root, "init", "-q", "-b", "main", str(repository))
            run(dependency, "commit", "-qm", "first", "--allow-empty")
            initial = run(dependency, "rev-parse", "HEAD")
            run(source, "submodule", "add", "-q", str(dependency), "dependency")
            run(source, "commit", "-qm", "base")
            base = run(source, "rev-parse", "HEAD")
            run(root, "clone", "-q", "--recurse-submodules", str(source), str(consumer))
            run(dependency, "commit", "-qm", "second", "--allow-empty")
            changed = run(dependency, "rev-parse", "HEAD")
            run(source, "update-index", "--cacheinfo", f"160000,{changed},dependency")
            run(source, "commit", "-qm", "change dependency")
            head = run(source, "rev-parse", "HEAD")
            run(source, "update-ref", "refs/pull/7/head", head)
            dependency.rename(root / "unavailable")
            redirect = {
                "GIT_CONFIG_COUNT": "1",
                "GIT_CONFIG_KEY_0": f"url.{source.as_posix()}.insteadOf",
                "GIT_CONFIG_VALUE_0": "https://github.com/owner/project.git",
            }
            with patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                    patch.object(pr_overlap, "_repository_root", return_value=consumer), patch.dict(os.environ, redirect):
                for recurse in ("on-demand", "true"):
                    run(consumer, "config", "fetch.recurseSubmodules", recurse)
                    for stale in (False, True):
                        with self.subTest(recurse=recurse, stale_head=stale):
                            prs = {7: {"ref": "refs/pr/7", "sha": "f" * 40 if stale else head}}
                            self.assertEqual(pr_overlap.fetch_heads(base, prs), base)
                            self.assertEqual(prs[7]["ref"], head)
                            self.assertEqual(run(consumer, "cat-file", "-t", head), "commit")
                            self.assertEqual(run(consumer / "dependency", "rev-parse", "HEAD"), initial)
                            self.assertEqual(run(consumer, "config", "fetch.recurseSubmodules"), recurse)

    def test_fetch_completes_shallow_history_before_comparing_paths(self):
        def run(where, *args):
            return subprocess.check_output(
                ["git", "-c", "user.name=Overlap Test", "-c", "user.email=test@example.com", *args],
                cwd=where, text=True,
            ).strip()

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / "source"
            consumer = root / "consumer"
            source.mkdir()
            run(source, "init", "-q", "-b", "main")
            workflow = source / "workflow.yml"
            workflow.write_text("old workflow\n", encoding="utf-8")
            run(source, "add", "workflow.yml")
            run(source, "commit", "-qm", "initial workflow")
            initial = run(source, "rev-parse", "HEAD")
            workflow.write_text("new workflow\n", encoding="utf-8")
            run(source, "commit", "-qam", "update workflow")
            common = run(source, "rev-parse", "HEAD")
            run(source, "commit", "-qm", "first main advance", "--allow-empty")
            run(source, "commit", "-qm", "second main advance", "--allow-empty")
            run(source, "switch", "-qc", "side", initial)
            run(source, "commit", "-qm", "short independent history", "--allow-empty")
            run(source, "switch", "-q", "main")
            run(source, "merge", "--no-ff", "-qm", "merge short history", "side")
            base = run(source, "rev-parse", "HEAD")
            run(source, "switch", "-qc", "peer", common)
            (source / "peer.txt").write_text("peer change\n", encoding="utf-8")
            run(source, "add", "peer.txt")
            run(source, "commit", "-qm", "peer change")
            head = run(source, "rev-parse", "HEAD")

            run(root, "clone", "-q", "--depth=3", "--branch", "main", source.as_uri(), str(consumer))
            run(consumer, "fetch", "-q", "origin", "refs/heads/peer")
            self.assertEqual(run(consumer, "merge-base", base, head), initial)
            self.assertIn("workflow.yml", run(consumer, "diff", "--name-only", initial, head).splitlines())

            run(consumer, "config", f"url.{source.as_uri()}.insteadOf", "https://github.com/owner/project.git")
            prs = {7: {"ref": "refs/pr/7", "sha": head}}
            original = Path.cwd()
            try:
                os.chdir(consumer)
                with patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                        patch.object(pr_overlap, "BASE_REF", base):
                    pr_overlap.fetch_heads(base, prs, check_existing=True)
                    paths, _, _ = pr_overlap.probe(prs[7])
            finally:
                os.chdir(original)
                pr_overlap._REPO_ROOTS.clear()

            self.assertEqual(run(consumer, "merge-base", base, head), common)
            self.assertEqual(paths, {"peer.txt"})

    def test_rejects_shallow_fork_history_after_successful_upstream_fetch(self):
        def run(where, *args):
            return subprocess.check_output(
                ["git", "-c", "user.name=Overlap Test", "-c", "user.email=test@example.com",
                 "-c", "commit.gpgsign=false", *args], cwd=where, text=True,
            ).strip()

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            upstream, fork, consumer = (root / name for name in ("upstream", "fork", "consumer"))
            upstream.mkdir()
            run(upstream, "init", "-q", "-b", "main")
            run(upstream, "commit", "-qm", "upstream base", "--allow-empty")
            base = run(upstream, "rev-parse", "HEAD")
            run(root, "clone", "-q", upstream.as_uri(), str(fork))
            run(fork, "switch", "-qc", "topic")
            for number in range(3):
                run(fork, "commit", "-qm", f"fork commit {number}", "--allow-empty")
            run(root, "clone", "-q", "--depth=2", "--branch", "topic", fork.as_uri(), str(consumer))
            run(consumer, "fetch", "-q", "--unshallow", "--no-write-fetch-head", upstream.as_uri(), base)
            self.assertEqual(run(consumer, "rev-parse", "--is-shallow-repository"), "true")
            run(consumer, "config", f"url.{upstream.as_uri()}.insteadOf", "https://github.com/owner/project.git")

            original = Path.cwd()
            try:
                os.chdir(consumer)
                with patch.object(pr_overlap, "REPO", "owner/project", create=True):
                    with self.assertRaisesRegex(ValueError, "repository is still shallow"):
                        pr_overlap.fetch_heads(base, {})
            finally:
                os.chdir(original)
                pr_overlap._REPO_ROOTS.clear()

            run(consumer, "fetch", "-q", "--unshallow", "origin")
            self.assertEqual(run(consumer, "merge-base", base, "HEAD"), base)

    def test_concurrent_fetches_do_not_replace_shared_refs(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            remote = root / "remote.git"
            source = root / "source"
            consumer = root / "consumer"
            source.mkdir()
            consumer.mkdir()

            def run(where, *args):
                return subprocess.run(
                    ["git", "-c", "user.name=Overlap Test", "-c", "user.email=test@example.com", *args],
                    cwd=where, capture_output=True, text=True, check=True, encoding="utf-8",
                ).stdout.strip()

            run(root, "init", "--bare", "-q", str(remote))
            run(source, "init", "-q", "-b", "main")
            run(source, "commit", "-qm", "base", "--allow-empty")
            base = run(source, "rev-parse", "HEAD")
            run(source, "commit", "-qm", "head", "--allow-empty")
            head = run(source, "rev-parse", "HEAD")
            run(source, "commit", "-qm", "newer head", "--allow-empty")
            newer_head = run(source, "rev-parse", "HEAD")
            run(source, "remote", "add", "origin", str(remote))
            run(source, "push", "-q", "origin", "HEAD:refs/heads/main")

            run(consumer, "init", "-q")
            run(consumer, "fetch", "-q", str(remote), "refs/heads/main")
            run(consumer, "fetch", "-q", str(remote), base)
            run(consumer, "update-ref", "refs/pr/base", base)
            run(consumer, "update-ref", "refs/pr/7", base)
            prs = {7: {"ref": "refs/pr/7", "sha": head, "author": "one", "depends": set()}}
            newer_prs = {7: {"ref": "refs/pr/7", "sha": newer_head, "author": "one", "depends": set()}}
            original = Path.cwd()
            try:
                os.chdir(consumer)
                pr_overlap._REPO_ROOTS.clear()
                redirect = {
                    "GIT_CONFIG_COUNT": "1",
                    "GIT_CONFIG_KEY_0": f"url.{remote.as_posix()}.insteadOf",
                    "GIT_CONFIG_VALUE_0": "https://github.com/owner/project.git",
                }
                with patch.object(pr_overlap, "REPO", "owner/project", create=True), patch.dict(os.environ, redirect):
                    with ThreadPoolExecutor(max_workers=2) as executor:
                        bases = list(executor.map(lambda requests: pr_overlap.fetch("main", requests), (prs, newer_prs)))
            finally:
                os.chdir(original)
                pr_overlap._REPO_ROOTS.clear()

            self.assertEqual(run(consumer, "rev-parse", "refs/pr/base"), base)
            self.assertEqual(run(consumer, "rev-parse", "refs/pr/7"), base)
            self.assertEqual(run(consumer, "rev-parse", "FETCH_HEAD"), base)
            self.assertEqual(bases, [newer_head, newer_head])
            self.assertEqual(prs[7]["ref"], head)
            self.assertEqual(newer_prs[7]["ref"], newer_head)

    def test_fetches_each_head_commit_the_api_reported(self):
        prs = {
            7: {"ref": "refs/pr/7", "sha": "a" * 40, "author": "one", "depends": set()},
            9: {"ref": "refs/pr/9", "sha": "b" * 40, "author": "two", "depends": set()},
        }
        with patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                patch.object(pr_overlap, "partial_clone_filter", return_value=""), \
                patch.object(pr_overlap, "git", side_effect=[f"{'c' * 40}\trefs/heads/main\n", "false\n", ""]) as git:
            self.assertEqual(pr_overlap.fetch("main", prs), "c" * 40)
        self.assertEqual([call.args for call in git.call_args_list], [
            ("ls-remote", "--exit-code", "https://github.com/owner/project.git", "refs/heads/main"),
            ("rev-parse", "--is-shallow-repository"),
            ("fetch", "--no-write-fetch-head", "--no-tags", "--no-recurse-submodules", "-q", "https://github.com/owner/project.git",
             "c" * 40, "a" * 40, "b" * 40),
        ])
        self.assertEqual([prs[7]["ref"], prs[9]["ref"]], ["a" * 40, "b" * 40])

    def test_batches_large_sets_of_pull_request_heads(self):
        prs = {
            number: {
                "ref": f"refs/pr/{number}", "sha": f"{number:040x}",
                "author": "contributor", "depends": set(),
            }
            for number in range(250)
        }
        with patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                patch.object(pr_overlap, "partial_clone_filter", return_value=""), \
                patch.object(pr_overlap, "git", side_effect=[f"{'f' * 40}\trefs/heads/main\n", "false\n", "", "", ""]) as git:
            pr_overlap.fetch("main", prs)
        self.assertEqual(git.call_count, 5)
        self.assertEqual([len(call.args) - 6 for call in git.call_args_list[2:]], [100, 100, 51])
        self.assertEqual(git.call_args_list[2].args[6], "f" * 40)
        self.assertEqual(git.call_args_list[-1].args[-1], "00000000000000000000000000000000000000f9")


class ConflictTests(unittest.TestCase):
    def test_uses_the_shared_base_parent_without_newer_merge_tree_option(self):
        first = {"tree": "first-tree", "files": {"shared.cpp"}, "added": set()}
        second = {"tree": "second-tree", "files": {"shared.cpp"}, "added": set()}
        with patch.object(pr_overlap, "merge", return_value=("merged-tree", set())) as merge:
            self.assertEqual(pr_overlap.conflicts(first, second), {})
        merge.assert_called_once_with("first-tree", "second-tree")

    def real_pull_requests(self, main_changes, older_changes, current_changes):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        root = Path(temporary.name).resolve()
        self.assertTrue(root.is_relative_to(Path(tempfile.gettempdir()).resolve()))
        self.addCleanup(os.chdir, os.getcwd())
        os.chdir(root)

        def git(*args):
            return subprocess.run(
                ["git", "-c", "user.name=Overlap Test", "-c", "user.email=test@example.com", *args],
                capture_output=True, text=True, encoding="utf-8", check=True).stdout.strip()

        git("init", "-q")
        git("config", "commit.gpgsign", "false")
        for name in ("shared.cpp", "other.cpp", "unrelated.cpp"):
            (root / name).write_text("int value = 0;\n", encoding="utf-8")
        git("add", ".")
        git("commit", "-qm", "test: create base")
        base = git("rev-parse", "HEAD")

        def branch(name, parent, changes):
            git("checkout", "-qb", name, parent)
            for path, value in changes.items():
                (root / path).write_text(f"int value = {value};\n", encoding="utf-8")
            git("add", ".")
            git("commit", "-qm", "test: change values", "--allow-empty")
            return git("rev-parse", "HEAD")

        older = branch("older", base, older_changes)
        main = branch("updated-base", base, main_changes)
        current = branch("current", main, current_changes)
        git("update-ref", "refs/pr/base", main)
        prs = {1: {"ref": current, "author": "current-author", "depends": set()},
               2: {"ref": older, "author": "older-author", "depends": set()}}
        for pr in prs.values():
            pr_overlap.scan(pr)
        return prs

    def test_reports_shared_files_when_older_pr_conflicts_with_main(self):
        prs = self.real_pull_requests({"shared.cpp": 2}, {"shared.cpp": 1}, {"shared.cpp": 3})
        self.assertIsNone(prs[2]["tree"])
        self.assertIsNotNone(prs[1]["tree"])
        found = pr_overlap.overlaps(prs, 1, 2)
        self.assertIsNotNone(found)
        self.assertEqual(found["uncompared"], {"shared.cpp"})
        report = pr_overlap.report({2: found}, "https://example.invalid/blob/base")
        self.assertIn("could not be completed", report)
        self.assertIn("`shared.cpp`", report)
        self.assertNotIn("Merging one will break the other", report)

    def test_conflict_in_another_file_does_not_hide_shared_changes(self):
        prs = self.real_pull_requests({"other.cpp": 2}, {"other.cpp": 1, "shared.cpp": 1}, {"shared.cpp": 3})
        self.assertIsNone(prs[2]["tree"])
        found = pr_overlap.overlaps(prs, 1, 2)
        self.assertIsNotNone(found)
        self.assertEqual(found["uncompared"], {"shared.cpp"})
        report = pr_overlap.report({2: found}, "https://example.invalid/blob/base")
        self.assertIn("| [PR 2](https://example.invalid/pull/2) | `other.cpp` |", report)

    @unittest.skipIf(os.name == "nt", "POSIX filenames containing a pipe or newline")
    def test_report_escapes_base_conflict_paths_in_a_table_cell(self):
        prs = self.real_pull_requests(
            {" spaced.cpp ": 2, "pipe|name.cpp": 2, "split\nname.cpp": 2},
            {" spaced.cpp ": 1, "pipe|name.cpp": 1, "split\nname.cpp": 1, "shared.cpp": 1},
            {"shared.cpp": 3},
        )
        found = pr_overlap.overlaps(prs, 1, 2)
        report = pr_overlap.report({2: found}, "https://example.invalid/blob/base")
        self.assertIn(r"| [PR 2](https://example.invalid/pull/2) | `  spaced.cpp  `<br>`pipe\|name.cpp`<br>`split\nname.cpp` |", report.splitlines()[-1])

    @unittest.skipIf(os.name == "nt" or sys.platform == "darwin", "filenames containing invalid UTF-8")
    def test_base_conflict_report_distinguishes_invalid_utf8_paths(self):
        names = ("raw\udcfe.cpp", "raw\udcff.cpp", r"raw\xff.cpp")
        prs = self.real_pull_requests(
            dict.fromkeys(names, 2),
            {**dict.fromkeys(names, 1), "shared.cpp": 1},
            {"shared.cpp": 3},
        )
        found = pr_overlap.overlaps(prs, 1, 2)
        report = pr_overlap.report({2: found}, "https://example.invalid/blob/base")
        for rendered in (r"`raw\xfe.cpp`", r"`raw\xff.cpp`", r"`raw\\xff.cpp`"):
            self.assertIn(rendered, report)
        report.encode("utf-8")

    def test_unmergeable_pr_with_no_shared_files_is_not_reported(self):
        prs = self.real_pull_requests({"other.cpp": 2}, {"other.cpp": 1}, {"unrelated.cpp": 3})
        self.assertIsNone(prs[2]["tree"])
        self.assertIsNone(pr_overlap.overlaps(prs, 1, 2))

    def test_mergeable_branches_still_report_confirmed_line_conflicts(self):
        prs = self.real_pull_requests({}, {"shared.cpp": 1}, {"shared.cpp": 2})
        self.assertTrue(all(pr["tree"] for pr in prs.values()))
        found = pr_overlap.overlaps(prs, 1, 2)
        self.assertEqual(found["conflicts"], {"shared.cpp": [(1, 1)]})
        self.assertNotIn("uncompared", found)

    def test_mixed_report_keeps_confirmed_and_uncompared_sections(self):
        rows = {2: {"added": set(), "conflicts": {"other.cpp": [(1, 1)]}},
                3: {"added": set(), "uncompared": {"shared.cpp"}}}
        report = pr_overlap.report(rows, "https://example.invalid/blob/base")
        self.assertIn("[L1]", report)
        self.assertIn("could not be completed", report)
        self.assertIn("`shared.cpp`", report)
        self.assertTrue(report.startswith(pr_overlap.MARKER))

    def test_uncompared_row_names_the_shared_functions(self):
        rows = {3: {"added": set(), "uncompared": {"shared.cpp"},
                    "uncompared_functions": {"shared_value"}}}
        report = pr_overlap.report(rows, "https://example.invalid/blob/base")
        self.assertIn("| [PR 3](https://example.invalid/pull/3) | `shared.cpp` | `shared_value` |", report)

    def test_report_links_pull_requests_without_cross_references(self):
        rows = {2: {"added": set(), "conflicts": {"other.cpp": [(1, 1)]}},
                3: {"added": set(), "uncompared": {"shared.cpp"}}}
        report = pr_overlap.report(rows, "https://github.com/owner/project/blob/base")
        self.assertIsNone(re.search(r"#\d|https://github\.com/owner/project/(pull|issues)/", report))
        self.assertIn("[PR 2](https://www.github.com/owner/project/pull/2)", report)
        self.assertIn("[PR 3](https://www.github.com/owner/project/pull/3)", report)


    def test_uncomparable_pull_request_reports_the_function_it_shares(self):
        previous = os.getcwd()
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            os.chdir(root)
            try:
                def git(*args):
                    return subprocess.run(
                        ["git", "-c", "user.name=Overlap Test", "-c", "user.email=test@example.com",
                         "-c", "commit.gpgsign=false", *args],
                        capture_output=True, text=True, encoding="utf-8", check=True).stdout.strip()

                source = root / "core/libs/prx/libExample/Impl.cpp"
                source.parent.mkdir(parents=True)
                source.write_text("int shared_value(int value) {\n    return value;\n}\n", encoding="utf-8")
                git("init", "-q")
                git("add", ".")
                git("commit", "-qm", "test: base")
                base = git("rev-parse", "HEAD")

                def edit(name, parent, text):
                    git("checkout", "-qb", name, parent)
                    source.write_text(text, encoding="utf-8")
                    git("add", ".")
                    git("commit", "-qm", f"test: {name}")
                    return git("rev-parse", "HEAD")

                older = edit("older", base, "int shared_value(int value) {\n    return value + 1;\n}\n")
                main = edit("updated", base, "int shared_value(int value) {\n    return value + 2;\n}\n")
                branch = edit("branch", main, "int shared_value(int value) {\n    return value + 3;\n}\n")
                git("update-ref", "refs/pr/base", main)
                prs = {1: {"ref": older, "author": "older-author", "depends": set()},
                       0: {"ref": branch, "author": None, "depends": set()}}
                for pr in prs.values():
                    pr_overlap.scan(pr)
                found = pr_overlap.overlaps(prs, 0, 1)
                self.assertIsNone(prs[1]["tree"])
                self.assertEqual(found["uncompared"], {"core/libs/prx/libExample/Impl.cpp"})
                self.assertEqual(found["uncompared_functions"], {"shared_value"})
            finally:
                os.chdir(previous)


    def test_uncomparable_pull_request_ignores_a_function_from_another_file(self):
        previous = os.getcwd()
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            os.chdir(root)
            try:
                def git(*args):
                    return subprocess.run(
                        ["git", "-c", "user.name=Overlap Test", "-c", "user.email=test@example.com",
                         "-c", "commit.gpgsign=false", *args],
                        capture_output=True, text=True, encoding="utf-8", check=True).stdout.strip()

                library = root / "core/libs/prx/libExample"
                library.mkdir(parents=True)
                shared = library / "Shared.cpp"
                first = library / "A.cpp"
                second = library / "B.cpp"
                shared.write_text("""int shared_value(int value) {
    return value;
}
""", encoding="utf-8")
                first.write_text("""int helper(int value) {
    return value;
}
""", encoding="utf-8")
                second.write_text("""int helper(int value) {
    return value + 1;
}
""", encoding="utf-8")
                git("init", "-q")
                git("add", ".")
                git("commit", "-qm", "test: base")
                base = git("rev-parse", "HEAD")

                def edit(name, parent, files):
                    git("checkout", "-qb", name, parent)
                    for path, text in files.items():
                        path.write_text(text, encoding="utf-8")
                    git("add", ".")
                    git("commit", "-qm", f"test: {name}")
                    return git("rev-parse", "HEAD")

                older = edit("older", base, {
                    shared: """int shared_value(int value) {
    return value + 1;
}
""",
                    first: """int helper(int value) {
    return value + 2;
}
"""})
                main = edit("updated", base, {
                    shared: """int shared_value(int value) {
    return value + 2;
}
"""})
                branch = edit("branch", main, {
                    shared: """int shared_value(int value) {
    return value + 3;
}
""",
                    second: """int helper(int value) {
    return value + 3;
}
"""})
                git("update-ref", "refs/pr/base", main)
                prs = {1: {"ref": older, "author": "older-author", "depends": set()},
                       0: {"ref": branch, "author": None, "depends": set()}}
                for pr in prs.values():
                    pr_overlap.scan(pr)
                found = pr_overlap.overlaps(prs, 0, 1)
                self.assertIsNone(prs[1]["tree"])
                self.assertEqual(found["uncompared"], {"core/libs/prx/libExample/Shared.cpp"})
                self.assertEqual(found["uncompared_functions"], {"shared_value"})
                self.assertNotIn("helper", found["uncompared_functions"])
            finally:
                os.chdir(previous)


class UnicodePathTests(unittest.TestCase):
    @unittest.skipIf(os.name == "nt", "POSIX filenames containing control characters")
    def test_control_characters_keep_exact_paths_in_scans_and_conflicts(self):
        previous = os.getcwd()
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            def git(*args):
                return subprocess.run(
                    ["git", "-c", "user.name=Overlap Test", "-c", "user.email=test@example.com",
                     "-c", "commit.gpgsign=false", *args], cwd=root,
                    capture_output=True, text=True, encoding="utf-8", check=True).stdout.strip()
            filenames = {"core/libs/prx/libExample/return\r.cpp", "core/libs/prx/libExample/tab\t.cpp", "core/libs/prx/libExample/line\n.cpp",
                         "core/libs/prx/libExample/quote\".cpp"}
            for filename in filenames:
                source = root / filename
                source.parent.mkdir(parents=True, exist_ok=True)
                source.write_text("int value = 0;\n", encoding="utf-8")
            git("init", "-q")
            git("add", ".")
            git("commit", "-qm", "test: create base")
            base = git("rev-parse", "HEAD")
            git("update-ref", "refs/pr/base", base)
            for branch, value in (("left", 1), ("right", 2)):
                git("checkout", "-qb", branch, base)
                for filename in filenames:
                    (root / filename).write_text(f"int value = {value};\n", encoding="utf-8")
                git("add", ".")
                git("commit", "-qm", "fix: change value")
            try:
                os.chdir(root)
                left, right = {"ref": "left"}, {"ref": "right"}
                pr_overlap.scan(left)
                pr_overlap.scan(right)
                self.assertEqual(left["files"], filenames)
                self.assertEqual(right["files"], filenames)
                self.assertEqual(pr_overlap.conflicts(left, right), {name: [(1, 1)] for name in filenames})
            finally:
                os.chdir(previous)


    def test_scans_and_reports_conflicts_with_git_path_quoting_enabled(self):
        previous = os.getcwd()
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)

            def git(*args):
                return subprocess.run(
                    ["git", "-c", "user.name=Overlap Test", "-c", "user.email=test@example.com",
                     "-c", "commit.gpgsign=false", *args], cwd=root,
                    capture_output=True, text=True, encoding="utf-8", check=True).stdout.strip()

            filename = "core/libs/prx/libSceExample/caf\u00e9 #1 (%20).cpp"
            source = root / filename
            source.parent.mkdir(parents=True)
            source.write_text("int value = 0;\n", encoding="utf-8")
            git("init", "-q")
            git("config", "core.quotePath", "true")
            git("add", ".")
            git("commit", "-qm", "test: create base")
            base = git("rev-parse", "HEAD")
            git("update-ref", "refs/pr/base", base)
            for branch, value in (("left", 1), ("right", 2)):
                git("checkout", "-qb", branch, base)
                source.write_text(f"int value = {value};\n", encoding="utf-8")
                git("add", ".")
                git("commit", "-qm", "fix: change value")
            try:
                os.chdir(root)
                left, right = {"ref": "left"}, {"ref": "right"}
                pr_overlap.scan(left)
                pr_overlap.scan(right)
                self.assertEqual(left["files"], {filename})
                self.assertEqual(right["files"], {filename})
                self.assertEqual(pr_overlap.conflicts(left, right), {filename: [(1, 1)]})
                blob = f"https://github.com/owner/project/blob/{base}"
                message = pr_overlap.report({7: {"conflicts": pr_overlap.conflicts(left, right), "added": set()}}, blob)
                link = message.split("[L1](", 1)[1].split(")", 1)[0]
                parsed = urlsplit(link)
                self.assertEqual(unquote(parsed.path), f"/owner/project/blob/{base}/{filename}")
                self.assertEqual(parsed.fragment, "L1")
                self.assertEqual(parsed.query, "")
            finally:
                os.chdir(previous)


class SubdirectoryTests(unittest.TestCase):
    @unittest.skipIf(os.name == "nt", "fake gh is a shell script")
    def test_branch_report_from_a_subdirectory_matches_the_root(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve() / "repo"
            fake = Path(directory) / "bin"
            fake.mkdir()

            def git(*args):
                return subprocess.run(
                    ["git", "-c", "user.name=Overlap Test", "-c", "user.email=test@example.com",
                     "-c", "commit.gpgsign=false", *args], cwd=root,
                    capture_output=True, text=True, encoding="utf-8", check=True).stdout.strip()

            filename = "core/libs/prx/libSceExample/Export.cpp"
            source = root / filename
            source.parent.mkdir(parents=True)
            source.write_text("int value = 0;\n", encoding="utf-8")
            (root / "tools").mkdir()
            (root / "tools" / "tool.py").write_text("print()\n", encoding="utf-8")
            git("init", "-q", "-b", "main")
            git("add", ".")
            git("commit", "-qm", "test: create base")
            heads = {}
            for branch, value in (("theirs", 1), ("mine", 2)):
                git("checkout", "-qb", branch, "main")
                source.write_text(f"int value = {value};\nint APS5_VABI sceExample() {{ return {value}; }}\n", encoding="utf-8")
                git("add", ".")
                git("commit", "-qm", "fix: change value")
                heads[branch] = git("rev-parse", "HEAD")
            pulls = [{"number": 7, "user": {"login": "someone"}, "head": {"sha": heads["theirs"], "ref": "theirs"}, "body": "Depends on: none"}]
            (fake / "pulls.json").write_text(json.dumps(pulls), encoding="utf-8")
            (fake / "gh").write_text(f"#!/bin/sh\ncat '{fake / 'pulls.json'}'\n", encoding="utf-8")
            (fake / "gh").chmod(0o755)
            environment = {**os.environ, "PATH": f"{fake}{os.pathsep}{os.environ['PATH']}", "GIT_CONFIG_COUNT": "1",
                           "GIT_CONFIG_KEY_0": f"url.{root.as_uri()}.insteadOf", "GIT_CONFIG_VALUE_0": "https://github.com/owner/project.git"}
            environment.pop("GITHUB_REPOSITORY", None)
            script = Path(pr_overlap.__file__).resolve()
            outputs = {}
            for subdirectory in (".", "tools", "core/libs/prx"):
                result = subprocess.run([sys.executable, str(script), "--repo", "owner/project", "--branch", "mine"],
                                        cwd=root / subdirectory, env=environment, capture_output=True, text=True,
                                        encoding="utf-8", timeout=60)
                self.assertEqual(result.returncode, 0, result.stderr)
                outputs[subdirectory] = result.stdout
            self.assertIn(f"`{filename}` [L1](", outputs["."])
            self.assertIn("| `sceExample` |", outputs["."])
            self.assertEqual(outputs["tools"], outputs["."])
            self.assertEqual(outputs["core/libs/prx"], outputs["."])
            result = subprocess.run([sys.executable, str(script), "--repo", "owner/project", "--out", "reports"],
                                    cwd=root / "tools", env=environment, capture_output=True, text=True,
                                    encoding="utf-8", timeout=60)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertTrue((root / "tools" / "reports" / "7.md").is_file())


class MarkdownCellTests(unittest.TestCase):
    def test_overlaps_are_checked_for_two_missing_authors(self):
        prs = {
            1: {"author": None, "depends": set(), "added": set(), "exports": {"libSceExample"},
                "fixes": {88}, "tree": True},
            2: {"author": None, "depends": set(), "added": set(), "exports": {"libSceExample"},
                "fixes": {88}, "tree": True},
        }
        with patch.object(pr_overlap, "conflicts", return_value={}):
            found = pr_overlap.overlaps(prs, 1, 2)
        self.assertEqual(found["exports"], {"libSceExample"})
        self.assertEqual(found["issues"], {88})

    def test_unknown_authors_are_not_treated_as_the_same_person(self):
        self.assertTrue(pr_overlap.different_authors(None, None))
        self.assertTrue(pr_overlap.different_authors(None, "author"))
        self.assertTrue(pr_overlap.different_authors(pr_overlap.LOCAL_AUTHOR, None))
        self.assertFalse(pr_overlap.different_authors("author", "author"))
        self.assertTrue(pr_overlap.different_authors("author", "other"))

    def test_lookup_report_uses_a_readable_fallback_for_missing_authors(self):
        report = pr_overlap.lookup_report(
            {"sceExample": {5}}, {"sceExample": {5}}, {}, {5: {"author": None, "title": "fix: example"}},
            "https://example.invalid/blob/base",
        )
        self.assertIn("by unknown author: fix: example", report)

    def test_regular_filename_is_unchanged(self):
        self.assertEqual(
            pr_overlap.cell({"normal.cpp"}),
            "`normal.cpp`",
        )

    def test_single_backtick_in_filename(self):
        self.assertEqual(
            pr_overlap.cell({"example`file.cpp"}),
            "`` example`file.cpp ``",
        )

    def test_multiple_backticks_in_filename(self):
        self.assertEqual(
            pr_overlap.cell({"example``file.cpp"}),
            "``` example``file.cpp ```",
        )

    def test_multiple_filenames_are_sorted(self):
        self.assertEqual(
            pr_overlap.cell({"normal.cpp", "example`file.cpp"}),
            "`` example`file.cpp ``<br>`normal.cpp`",
        )


    def test_conflict_spans_with_backticks(self):
        result = pr_overlap.spans(
            {"example`file.cpp": [(5, 5)]},
            "https://github.com/boykopovar/AnyPS5/blob/main",
        )

        self.assertIn(
            "`` example`file.cpp ``",
            result,
        )
        self.assertIn(
            "example%60file.cpp#L5",
            result,
        )


class ReportSizeCapTests(unittest.TestCase):
    CAP_UNDER_GITHUB_LIMIT = 60000

    def test_empty_report_stays_empty(self):
        self.assertEqual(pr_overlap.report({}, "https://example.invalid/blob/base"), "")

    def test_small_report_is_byte_identical_to_the_uncapped_output(self):
        rows = {2: {"added": set(), "conflicts": {"other.cpp": [(1, 1)]}},
                3: {"added": set(), "uncompared": {"shared.cpp"}}}
        report = pr_overlap.report(rows, "https://example.invalid/blob/base")
        self.assertEqual(report, (
            f"{pr_overlap.MARKER}\n"
            "Other open pull requests touch the same code. Merging one will break the other, "
            "or both implement the same thing. If this one builds on them, list them in **Depends on**.\n"
            "\n"
            "| Pull request | Conflicting files (lines on `main`) | Same exports | Same new files |\n"
            "|---|---|---|---|\n"
            "| [PR 2](https://example.invalid/pull/2) | `other.cpp` [L1](https://example.invalid/blob/base/other.cpp#L1) |  |  |\n"
            "\n"
            "Some comparisons could not be completed because a pull request conflicts with the base branch. "
            "Review these shared files and the functions each diff names before concluding that there is no overlap.\n"
            "\n"
            "| Pull request | Shared files not compared | Same functions (from the diff) |\n"
            "|---|---|---|\n"
            "| [PR 3](https://example.invalid/pull/3) | `shared.cpp` |  |\n"
        ))
        self.assertLessEqual(len(report), self.CAP_UNDER_GITHUB_LIMIT)

    def test_uncompared_section_after_main_exports_starts_a_new_paragraph(self):
        rows = {3: {"added": set(), "uncompared": {"shared.cpp"}}}
        main_exports = {"sceFoo": {"same_key": {("core/libs/prx/libSceX", "AAAAAAAAAAA")}, "other_libraries": set()}}
        report = pr_overlap.report(rows, "https://example.invalid/blob/base", main_exports)
        self.assertEqual(report, (
            f"{pr_overlap.MARKER}\n"
            "Exports with a name or library/NID already present in `main`:\n"
            "\n"
            "- `sceFoo` (same library/NID already present: core/libs/prx/libSceX (AAAAAAAAAAA))\n"
            "\n"
            "Some comparisons could not be completed because a pull request conflicts with the base branch. "
            "Review these shared files and the functions each diff names before concluding that there is no overlap.\n"
            "\n"
            "| Pull request | Shared files not compared | Same functions (from the diff) |\n"
            "|---|---|---|\n"
            "| [PR 3](https://example.invalid/pull/3) | `shared.cpp` |  |\n"
        ))

    def test_pathological_report_with_many_overlaps_and_paths_is_capped(self):
        rows = {
            number: {
                "added": {f"new/file{number}_{i}.cpp" for i in range(3)},
                "conflicts": {f"core/libs/prx/libExample/path_{number}_{i}.cpp": [(1, 1), (10, 20)] for i in range(5)},
                "exports": {f"sceExample{number}_{i}" for i in range(3)},
            }
            for number in range(2, 400)
        }
        report = pr_overlap.report(rows, "https://github.com/boykopovar/AnyPS5/blob/deadbeef")
        self.assertLessEqual(len(report), self.CAP_UNDER_GITHUB_LIMIT)
        self.assertTrue(report.startswith(pr_overlap.MARKER))
        match = re.search(r"_Report truncated: (\d+) more lines omitted\._\n\Z", report)
        self.assertIsNotNone(match)
        self.assertGreater(int(match.group(1)), 0)
        lines = report.split("\n")
        table_rows = [line for line in lines if line.startswith("|")]
        self.assertTrue(table_rows)
        self.assertEqual(table_rows[1], "|---|---|---|---|")
        pipe_counts = {line.count("|") for line in table_rows}
        self.assertEqual(pipe_counts, {5})

    def test_base_conflict_paths_cannot_displace_uncompared_rows(self):
        rows = {
            2: {"added": set(), "uncompared": {r"shared\path.cpp"},
                "base_conflicts": ({f"core/libs/prx/libExample/path_{i}.cpp" for i in range(2000)},)},
            3: {"added": set(), "uncompared": {"other.cpp"}},
        }
        legacy = (
            f"{pr_overlap.MARKER}\n"
            "Some comparisons could not be completed because a pull request conflicts with the base branch. "
            "Review these shared files and the functions each diff names before concluding that there is no overlap.\n\n"
            "| Pull request | Shared files not compared | Same functions (from the diff) |\n"
            "|---|---|---|\n"
            r"| [PR 2](https://example.invalid/pull/2) | `shared\path.cpp` |  |" "\n"
            "| [PR 3](https://example.invalid/pull/3) | `other.cpp` |  |\n"
        )
        with patch.object(pr_overlap, "MAX_REPORT_CHARS", len(legacy)):
            self.assertEqual(pr_overlap.report(rows, "https://example.invalid/blob/base"), legacy)

    def test_oversized_base_conflict_paths_leave_room_for_later_diagnostics(self):
        oversized = "x" * (self.CAP_UNDER_GITHUB_LIMIT + 1)
        rows = {
            2: {"added": set(), "uncompared": {"shared.cpp"},
                "base_conflicts": ({oversized},)},
            3: {"added": set(), "uncompared": {"other.cpp"}, "base_conflicts": ({"extra.cpp"},)},
        }
        with patch.object(pr_overlap, "code_span", wraps=pr_overlap.code_span) as format_path:
            report = pr_overlap.report(rows, "https://example.invalid/blob/base")
        self.assertFalse(any(call.args[0] == oversized for call in format_path.call_args_list))
        self.assertIn("| [PR 2](https://example.invalid/pull/2) | `shared.cpp` |", report)
        self.assertIn("| [PR 3](https://example.invalid/pull/3) | `other.cpp` |", report)
        self.assertIn("| [PR 3](https://example.invalid/pull/3) | `extra.cpp` |", report)
        self.assertLessEqual(len(report), self.CAP_UNDER_GITHUB_LIMIT)

    def test_single_oversized_row_still_yields_a_capped_report(self):
        rows = {2: {"added": set(),
                    "conflicts": {f"core/libs/prx/libExample/path_{i}.cpp": [(1, 2)] for i in range(2000)}}}
        report = pr_overlap.report(rows, "https://github.com/boykopovar/AnyPS5/blob/deadbeef")
        self.assertLessEqual(len(report), self.CAP_UNDER_GITHUB_LIMIT)
        self.assertTrue(report.startswith(pr_overlap.MARKER))
        self.assertRegex(report, r"_Report truncated: \d+ more lines omitted\._\n\Z")


class CommitGraphTests(unittest.TestCase):
    def test_full_clone_workflows_write_a_commit_graph_before_scanning(self):
        workflows = Path(__file__).resolve().parents[2] / ".github/workflows"
        for name, tool in (("pr-overlap.yml", "tools/pr_overlap.py"), ("pages.yml", "tools/progress_prs.py")):
            with self.subTest(workflow=name):
                steps = (workflows / name).read_text(encoding="utf-8").split("\n      - ")
                checkout = next(i for i, step in enumerate(steps) if step.startswith("uses: actions/checkout@"))
                self.assertIn("fetch-depth: 0", steps[checkout])
                self.assertEqual(steps[checkout + 1].split(), ["run:", "git", "commit-graph", "write", "--reachable", "continue-on-error:", "true"])
                self.assertGreater(next(i for i, step in enumerate(steps) if f"python3 {tool}" in step), checkout + 1)


class CommentStateTests(unittest.TestCase):
    def setUp(self):
        if os.name == "nt" or not all(shutil.which(tool) for tool in ("bash", "jq", "sed", "sha256sum")):
            self.skipTest("the workflow step runs in bash with jq, sed and sha256sum on Linux")
        lines = (Path(__file__).resolve().parents[2] / ".github/workflows/pr-overlap.yml").read_text(encoding="utf-8").splitlines()
        start = next(index for index, line in enumerate(lines) if "tools/pr_overlap.py" in line)
        indent = len(lines[start]) - len(lines[start].lstrip())
        while start > 0 and len(lines[start - 1]) - len(lines[start - 1].lstrip()) == indent:
            start -= 1
        step = []
        for line in lines[start:]:
            if line.strip() and len(line) - len(line.lstrip()) < indent:
                break
            step.append(line[indent:])
        self.step = "\n".join(step).replace("${{ github.event.repository.default_branch }}", "main")
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        (self.root / "overlap").mkdir()

    def tearDown(self):
        self.temp.cleanup()

    def report(self, commit, lines):
        found = {7: {"conflicts": {"core/a.cpp": [lines]}, "added": set()}}
        return pr_overlap.report(found, f"https://github.com/owner/project/blob/{commit}")

    def run_step(self, report, comment, hour="08"):
        (self.root / "overlap" / "42.md").write_bytes(report.encode("utf-8"))
        (self.root / "comment").write_bytes((json.dumps([5, comment]) + "\n" if comment else "").encode("utf-8"))
        calls = self.root / "calls"
        calls.write_text("", encoding="utf-8")
        script = "\n".join([
            "set -eo pipefail",
            "python3() { :; }",
            f"date() {{ echo {hour}; }}",
            'gh() { printf \'%s\\n\' "$*" >> "$RUNNER_TEMP/calls"; case "$*" in "api repos/"*) cat "$RUNNER_TEMP/comment";; esac; }',
            self.step,
        ])
        (self.root / "step.sh").write_bytes(script.encode("utf-8"))
        environment = dict(os.environ, RUNNER_TEMP=str(self.root), GH_REPO="owner/project")
        result = subprocess.run(["bash", "step.sh"], cwd=self.root, env=environment, capture_output=True, text=True, timeout=20)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return [call.split(" ")[:3] for call in calls.read_text(encoding="utf-8").splitlines()]

    def test_new_main_commit_alone_makes_no_requests(self):
        first = self.report("a" * 40, (3, 4))
        self.assertEqual(self.run_step(first, None), [["api", "repos/owner/project/issues/42/comments", "--paginate"], ["pr", "comment", "42"]])
        self.assertEqual(self.run_step(self.report("b" * 40, (3, 4)), first), [])

    def test_unchanged_report_is_rechecked_in_the_hour_of_its_number(self):
        first = self.report("a" * 40, (3, 4))
        lookup = ["api", "repos/owner/project/issues/42/comments", "--paginate"]
        self.run_step(first, None)
        self.assertEqual(self.run_step(first, first, hour="18"), [lookup])
        self.assertEqual(self.run_step(first, None, hour="18"), [lookup, ["pr", "comment", "42"]])
        self.assertEqual(self.run_step(first, None, hour="19"), [])

    def test_lost_state_reads_the_comment_without_rewriting_it(self):
        (self.root / "overlap-state.json").write_text("{}", encoding="utf-8")
        self.assertEqual(self.run_step(self.report("b" * 40, (3, 4)), self.report("a" * 40, (3, 4))), [["api", "repos/owner/project/issues/42/comments", "--paginate"]])

    def test_changed_lines_still_update_the_comment(self):
        first = self.report("a" * 40, (3, 4))
        self.run_step(first, None)
        self.assertEqual(self.run_step(self.report("b" * 40, (5, 6)), first), [["api", "repos/owner/project/issues/42/comments", "--paginate"], ["api", "-X", "PATCH"]])

    def test_changed_base_conflict_path_updates_the_comment(self):
        def report(object_name):
            rows = {7: {"added": set(), "uncompared": {"core/shared.cpp"},
                        "base_conflicts": ({f"assets/blob/{object_name}/generated.cpp"},)}}
            return pr_overlap.report(rows, "https://github.com/owner/project/blob/main")

        first = report("a" * 40)
        self.run_step(first, None)
        calls = self.run_step(report("b" * 40), first)
        self.assertEqual(calls, [["api", "repos/owner/project/issues/42/comments", "--paginate"], ["api", "-X", "PATCH"]])


class HelperPathTests(unittest.TestCase):
    def test_git_diff_paths_with_spaces_and_tabs_match_name_only_paths(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)

            def git(*args):
                return subprocess.run(["git", *args], cwd=root, check=True, capture_output=True, text=True).stdout

            git("init", "-q")
            git("config", "user.name", "test")
            git("config", "user.email", "test@example.invalid")
            files = {
                "words with spaces.cpp": "int shared_helper() { return 1; }\n",
                "file\twith-tab.cpp": "int tab_helper() { return 1; }\n",
                "deleted file.cpp": "int deleted_helper() { return 1; }\n",
            }
            for name, content in files.items():
                (root / name).write_text(content, encoding="utf-8")
            git("add", "-A")
            git("commit", "-qm", "base")
            base = git("rev-parse", "HEAD").strip()
            (root / "words with spaces.cpp").write_text("int shared_helper() { return 2; }\n", encoding="utf-8")
            (root / "file\twith-tab.cpp").write_text("int tab_helper() { return 2; }\n", encoding="utf-8")
            (root / "deleted file.cpp").unlink()
            git("add", "-A")
            git("commit", "-qm", "first change")
            first = git("rev-parse", "HEAD").strip()
            diff = git("diff", "--no-ext-diff", "--unified=0", base, first, "--")
            expected = set(filter(None, git("diff", "--name-only", "-z", base, first, "--").split("\0")))
            self.assertEqual({path for path, _ in pr_overlap.changed_hunks(diff, "+")}, expected - {"deleted file.cpp"})
            self.assertEqual({path for path, _ in pr_overlap.changed_hunks(diff, "-")}, expected)
            first_functions = pr_overlap.diff_file_functions(diff)
            self.assertEqual(first_functions["words with spaces.cpp"], {"shared_helper"})
            self.assertEqual(first_functions["file\twith-tab.cpp"], {"tab_helper"})

            git("checkout", "-q", "--detach", base)
            (root / "words with spaces.cpp").write_text("int shared_helper() { return 3; }\n", encoding="utf-8")
            git("add", "-A")
            git("commit", "-qm", "second change")
            second = git("rev-parse", "HEAD").strip()
            second_diff = git("diff", "--no-ext-diff", "--unified=0", base, second, "--")
            second_functions = pr_overlap.diff_file_functions(second_diff)
            overlap = pr_overlap.overlaps({
                1: {"author": "first", "depends": set(), "added": set(), "exports": set(), "fixes": set(),
                    "tree": None, "files": {"words with spaces.cpp"}, "file_functions": first_functions},
                2: {"author": "second", "depends": set(), "added": set(), "exports": set(), "fixes": set(),
                    "tree": None, "files": {"words with spaces.cpp"}, "file_functions": second_functions},
            }, 1, 2)
            self.assertEqual(overlap["uncompared_functions"], {"shared_helper"})

    def test_code_span_uses_a_longer_delimiter_when_the_item_has_backticks(self):
        self.assertEqual(pr_overlap.code_span("plain"), "`plain`")
        self.assertEqual(pr_overlap.code_span("a`b"), "`` a`b ``")

    def test_library_for_path_names_the_library_directory_only(self):
        self.assertEqual(pr_overlap.library_for_path("core/libs/prx/libSceFoo/src/Export.cpp"),
                         "core/libs/prx/libSceFoo")
        self.assertEqual(pr_overlap.library_for_path("core/libs/prx/libSceFoo"), "core/libs/prx/libSceFoo")
        self.assertEqual(pr_overlap.library_for_path("core/libs/prx"), "")
        self.assertEqual(pr_overlap.library_for_path("tools/pr_overlap.py"), "")

    def test_canonical_drops_the_postfix_and_the_disambiguator(self):
        self.assertEqual(pr_overlap.canonical("sceFoo_nid_postfix"), "sceFoo")
        self.assertEqual(pr_overlap.canonical("sceFoo_nid_disambig2_nid_postfix"), "sceFoo")
        self.assertEqual(pr_overlap.canonical("sceFoo"), "sceFoo")

    def test_diff_functions_reads_the_enclosing_function_from_each_hunk(self):
        diff = ("@@ -2 +2 @@ int shared_value(int value) {\n"
                "-    return value + 1;\n"
                "+    return value + 2;\n"
                "@@ -40 +40 @@ void other() {\n"
                "-    value = 1;\n"
                "+    value = 2;\n")
        self.assertEqual(pr_overlap.diff_functions(diff), {"shared_value", "other"})

    def test_diff_functions_ignores_keywords_and_parameter_types(self):
        diff = ("@@ -563 +563 @@ bool GuestAllocationsForRegistered_nid_postfix(void*, const void* pointer, std::size_t bytes, const std::function<void(const void*, std::size_t)>& visit) {\n"
                "@@ -228 +228 @@ void GuestAllocationsSetGpuMapObserver_nid_postfix(void (*callback)(const Mapped& ranges, std::uint64_t generation)) {\n")
        found = pr_overlap.diff_functions(diff)
        self.assertEqual(found, {"GuestAllocationsForRegistered_nid_postfix", "GuestAllocationsSetGpuMapObserver_nid_postfix"})
        self.assertNotIn("void", found)

    def test_diff_functions_names_nothing_for_a_static_assert_hunk(self):
        diff = ("@@ -5 +5 @@ static_assert(sizeof(KernelTimespec) == 16);\n"
                "@@ -7 +7 @@ static_assert(valid_layout());\n"
                "@@ -9 +9 @@ static_assert(sizeof(SceRtcTick) == 8);\n")
        self.assertEqual(pr_overlap.diff_functions(diff), set())

    def test_diff_functions_keeps_a_return_type_that_starts_with_static_assert(self):
        diff = "@@ -12 +12 @@ static_assert_result check_layout() {\n"
        self.assertEqual(pr_overlap.diff_functions(diff), {"check_layout"})

    def test_diff_file_functions_keeps_the_file_each_hunk_belongs_to(self):
        diff = """diff --git a/core/libs/prx/libExample/A.cpp b/core/libs/prx/libExample/A.cpp
--- a/core/libs/prx/libExample/A.cpp
+++ b/core/libs/prx/libExample/A.cpp
@@ -2 +2 @@ int helper(int value) {
-    return value + 1;
+    return value + 2;
diff --git a/core/libs/prx/libExample/B.cpp b/core/libs/prx/libExample/B.cpp
--- a/core/libs/prx/libExample/B.cpp
+++ b/core/libs/prx/libExample/B.cpp
@@ -2 +2 @@ int other(int value) {
-    return value + 1;
+    return value + 2;
"""
        self.assertEqual(pr_overlap.diff_file_functions(diff), {
            "core/libs/prx/libExample/A.cpp": {"helper"},
            "core/libs/prx/libExample/B.cpp": {"other"}})

    def test_diff_file_functions_ignores_header_like_content_lines(self):
        diff = """diff --git a/core/libs/prx/libExample/A.cpp b/core/libs/prx/libExample/A.cpp
--- a/core/libs/prx/libExample/A.cpp
+++ b/core/libs/prx/libExample/A.cpp
@@ -2 +2 @@ int helper(int value) {
--- other.cpp
+++ "\\x"
"""
        self.assertEqual(pr_overlap.diff_file_functions(diff), {"core/libs/prx/libExample/A.cpp": {"helper"}})

    def test_depends_on_reads_plain_and_linked_pull_request_numbers(self):
        self.assertEqual(pr_overlap.depends_on("- [ ] Depends on: #12, #34"), {12, 34})
        self.assertEqual(pr_overlap.depends_on("- [ ] Depends on: none"), set())
        self.assertEqual(pr_overlap.depends_on(
            "- [ ] Depends on: [#7](https://github.com/boykopovar/AnyPS5/pull/7)"), {7})
        self.assertEqual(pr_overlap.depends_on(""), set())
class FixesTests(unittest.TestCase):
    def test_fixes_reads_the_template_field_and_closing_keywords(self):
        self.assertEqual(pr_overlap.fixes("- [x] Fixes: Fixes #22530"), {22530})
        self.assertEqual(pr_overlap.fixes("- [x] Fixes: #12, #34 and #56"), {12, 34, 56})
        self.assertEqual(pr_overlap.fixes("- [x] Fixes: Fixes #12, closes #34"), {12, 34})
        self.assertEqual(pr_overlap.fixes("This resolves #7.\n- [x] Fixes: none"), {7})
        self.assertEqual(pr_overlap.fixes(
            "- [x] Fixes: [the crash](https://github.com/boykopovar/AnyPS5/issues/9)"), {9})
        self.assertEqual(pr_overlap.fixes("- [x] Fixes: Fixes https://github.com/boykopovar/AnyPS5/issues/11"), {11})

    def test_fixes_ignores_none_comments_and_other_words(self):
        self.assertEqual(pr_overlap.fixes("- [ ] Fixes: <!-- issue it closes as Fixes #N, or none -->"), set())
        self.assertEqual(pr_overlap.fixes("- [x] Fixes: none\nUnrelated issue #42"), set())
        self.assertEqual(pr_overlap.fixes("<!-- Fixes #3 -->"), set())
        self.assertEqual(pr_overlap.fixes("strip the prefixes #5 and the hot-fixes #6"), set())
        self.assertEqual(pr_overlap.fixes("- [x] Depends on: #8"), set())
        self.assertEqual(pr_overlap.fixes(None), set())

    def test_pull_requests_by_other_authors_that_fix_one_issue_are_reported(self):
        prs = {1: {"author": "first", "depends": set(), "fixes": {22530, 7}, "tree": "a", "files": {"a.cpp"}, "added": set()},
               2: {"author": "second", "depends": set(), "fixes": {22530}, "tree": "b", "files": {"b.cpp"}, "added": set()},
               3: {"author": "first", "depends": set(), "fixes": {7}, "tree": "c", "files": {"c.cpp"}, "added": set()},
               4: {"author": "third", "depends": {1}, "fixes": {22530}, "tree": "d", "files": {"d.cpp"}, "added": set()}}
        found = pr_overlap.overlaps(prs, 1, 2)
        self.assertEqual(found["issues"], {22530})
        self.assertIsNone(pr_overlap.overlaps(prs, 1, 3))
        self.assertIsNone(pr_overlap.overlaps(prs, 1, 4))
        self.assertIsNone(pr_overlap.overlaps(prs, 2, 3))

    def test_report_lists_the_shared_issue_without_cross_references(self):
        rows = {2: {"added": set(), "conflicts": {}, "exports": set(), "issues": {22530}},
                3: {"added": set(), "conflicts": {"other.cpp": [(1, 1)]}, "exports": set(), "issues": set()}}
        report = pr_overlap.report(rows, "https://github.com/owner/project/blob/base")
        self.assertIsNone(re.search(r"#\d|https://github\.com/owner/project/(pull|issues)/", report))
        self.assertIn(
            "\n\nOther open pull requests say they fix the same issue, so they may implement the same thing:\n\n"
            "- [PR 2](https://www.github.com/owner/project/pull/2): "
            "[issue 22530](https://www.github.com/owner/project/issues/22530)\n", report)
        self.assertNotIn("[PR 2](https://www.github.com/owner/project/pull/2) |", report)
        self.assertIn("| [PR 3](https://www.github.com/owner/project/pull/3) |", report)


class PageAndCacheHelperTests(unittest.TestCase):
    def test_decode_pages_reads_consecutive_json_arrays(self):
        self.assertEqual(pr_overlap.decode_pages("[1]\n[2, 3] [] "), [[1], [2, 3], []])

    def test_decode_pages_refuses_a_non_array_page(self):
        with self.assertRaisesRegex(ValueError, "non-array page"):
            pr_overlap.decode_pages("{}")

    def test_repair_escapes_keeps_valid_escapes_and_doubles_invalid_ones(self):
        self.assertEqual(pr_overlap.repair_escapes("a\\nb"), "a\\nb")
        self.assertEqual(pr_overlap.repair_escapes("\\q"), "\\\\q")

    def test_export_cache_round_trips_files_for_the_same_version(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "cache.json"
            pr_overlap.save_export_cache(path, 2, {"libA": ["x"]})
            self.assertEqual(pr_overlap.load_export_cache(path, 2), {"libA": ["x"]})

    def test_export_cache_is_ignored_when_stale_or_unreadable(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "cache.json"
            pr_overlap.save_export_cache(path, 2, {"libA": ["x"]})
            self.assertEqual(pr_overlap.load_export_cache(path, 3), {})
            path.write_text("[not json", encoding="utf-8")
            self.assertEqual(pr_overlap.load_export_cache(path, 2), {})
            self.assertEqual(pr_overlap.load_export_cache(Path(directory) / "missing.json", 2), {})
class CellAndDependencyTests(unittest.TestCase):
    def test_cell_lists_sorted_code_spans_joined_by_breaks(self):
        self.assertEqual(pr_overlap.cell({"b", "a"}), "`a`<br>`b`")
        self.assertEqual(pr_overlap.cell(None), "")

    def test_dependencies_follow_chains_and_ignore_unknown_numbers(self):
        prs = {1: {"depends": {2}}, 2: {"depends": {3}}, 3: {"depends": set()}}
        self.assertEqual(pr_overlap.dependencies(prs, 1), {2, 3})
        self.assertEqual(pr_overlap.dependencies({1: {"depends": {9}}}, 1), set())
    def test_dependencies_terminate_on_a_cycle(self):
        prs = {1: {"depends": {2}}, 2: {"depends": {1}}}
        self.assertEqual(pr_overlap.dependencies(prs, 1), {1, 2})
class TruncationTests(unittest.TestCase):
    def test_truncated_keeps_the_longest_prefix_that_fits_and_names_the_rest(self):
        lines = ["x" * 30000, "y" * 30000, "z" * 30000]
        text = pr_overlap.truncated(lines)
        self.assertTrue(text.startswith("x" * 30000 + "\n_Report truncated: 2 more lines omitted._"))

    def test_truncated_output_stays_within_the_report_limit(self):
        lines = ["x" * 30000, "y" * 30000, "z" * 30000]
        self.assertLessEqual(len(pr_overlap.truncated(lines)), pr_overlap.MAX_REPORT_CHARS)
class ExportScanTests(unittest.TestCase):
    def test_exports_reads_added_export_names_only(self):
        diff = "+APS5_VABI sceFoo(int a) {\n-APS5_VABI sceBar(int b) {\n+ other\n"
        self.assertEqual(pr_overlap.exports(diff, "+"), {"sceFoo"})

    def test_exports_skips_unpatched_names(self):
        self.assertEqual(pr_overlap.exports("+APS5_VABI sceFoo_nid_no_patch(int a) {\n", "+"), set())

    def test_source_exports_keys_each_export_by_library_and_nid(self):
        import nid_names
        text = "int APS5_VABI sceFoo(int a) { return a; }\n"
        self.assertEqual(pr_overlap.source_exports(text, "libA"),
                         {("libA", nid_names.compute_nid("sceFoo")): {"sceFoo"}})
        self.assertEqual(pr_overlap.source_exports("int APS5_VABI sceFoo_nid_no_patch(int a) { return a; }\n", "libA"), {})

class BlobTextsTests(unittest.TestCase):
    def test_empty_blob_list_runs_no_command(self):
        with patch.object(pr_overlap.subprocess, "run") as run:
            self.assertEqual(pr_overlap.blob_texts("root", []), {})
        run.assert_not_called()

    def test_batch_output_is_split_by_declared_sizes(self):
        output = b"aaa blob 5\nhello\nbbb blob 6\nab\ncde\nccc blob 0\n\n"
        with patch.object(pr_overlap.subprocess, "run") as run:
            run.return_value.stdout = output
            texts = pr_overlap.blob_texts("root", ["aaa", "bbb", "ccc"])
        self.assertEqual(texts, {"aaa": "hello", "bbb": "ab\ncde", "ccc": ""})
        self.assertEqual(run.call_args.kwargs["input"], b"aaa\nbbb\nccc\n")

    def test_invalid_utf8_is_replaced(self):
        with patch.object(pr_overlap.subprocess, "run") as run:
            run.return_value.stdout = b"aaa blob 2\n\xff\xfe\n"
            texts = pr_overlap.blob_texts("root", ["aaa"])
        self.assertEqual(texts["aaa"], "\ufffd\ufffd")


class BaseSourcesTests(unittest.TestCase):
    def listing(self, *entries):
        return "".join(f"{mode} {kind} {blob}\t{name}\0" for mode, kind, blob, name in entries).encode()

    def test_keeps_only_regular_non_test_cpp_blobs(self):
        output = self.listing(
            ("100644", "blob", "a1", "core/libs/prx/libX/Export.cpp"),
            ("100644", "blob", "a2", "core/libs/prx/libX/src/Impl.cpp"),
            ("100644", "blob", "b1", "core/libs/prx/libX/Export.hpp"),
            ("120000", "blob", "b2", "core/libs/prx/libX/Link.cpp"),
            ("100644", "blob", "b3", "core/libs/prx/libX/tests/Test.cpp"),
            ("100644", "blob", "b4", "core/libs/prx/libX/Tests/Case.cpp"),
            ("160000", "commit", "b5", "core/libs/prx/libX/sub.cpp"),
        )
        with patch.object(pr_overlap.subprocess, "run") as run:
            run.return_value.stdout = output
            sources = pr_overlap.base_sources("root", "refs/pr/base")
        self.assertEqual(sources, [("a1", "core/libs/prx/libX/Export.cpp"), ("a2", "core/libs/prx/libX/src/Impl.cpp")])
        self.assertEqual(run.call_args.args[0][-4:], ["-z", "refs/pr/base", "--", "core/libs"])

    def test_empty_listing_has_no_sources(self):
        with patch.object(pr_overlap.subprocess, "run") as run:
            run.return_value.stdout = b""
            self.assertEqual(pr_overlap.base_sources("root", "ref"), [])


class MergeBaseTests(unittest.TestCase):
    def test_single_merge_base_is_returned(self):
        with patch.object(pr_overlap, "git", return_value="abc\n") as git:
            self.assertEqual(pr_overlap.merge_base("refs/pr/1"), "abc")
        git.assert_called_once_with("merge-base", "--all", pr_overlap.BASE_REF, "refs/pr/1")

    def test_multiple_bases_pick_the_one_with_the_smallest_diff(self):
        def fake_git(*args):
            if args[0] == "merge-base":
                return "one two three\n"
            return {"one": "a\0b\0c\0", "two": "a\0", "three": "a\0b\0"}[args[4]]
        with patch.object(pr_overlap, "git", side_effect=fake_git):
            self.assertEqual(pr_overlap.merge_base("refs/pr/2"), "two")


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--shard":
        if len(sys.argv) != 3 or "/" not in sys.argv[2]:
            print("usage: test_pr_overlap.py --shard INDEX/COUNT", file=sys.stderr)
            raise SystemExit(2)
        try:
            shard_index, shard_count = (int(part) for part in sys.argv[2].split("/", 1))
            suite = pr_overlap_test_shard(shard_index, shard_count)
        except ValueError as error:
            print(f"invalid shard: {error}", file=sys.stderr)
            raise SystemExit(2)
        result = unittest.TextTestRunner().run(suite)
        raise SystemExit(0 if result.wasSuccessful() else 1)
    unittest.main()
