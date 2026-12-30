import contextlib
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pr_overlap


def pull(number):
    return {"number": number, "head": {"sha": f"{number:040x}", "ref": f"branch{number}"}, "user": {"login": "someone"}, "body": ""}


class ProgressTests(unittest.TestCase):
    def capture(self, function, *args):
        stderr = io.StringIO()
        with contextlib.redirect_stderr(stderr):
            result = function(*args)
        return result, stderr.getvalue().splitlines()

    def test_listing_reports_the_number_of_open_pull_requests(self):
        pages = json.dumps([pull(n) for n in range(1, 101)]) + "\n" + json.dumps([pull(n) for n in range(101, 151)])
        with patch.object(pr_overlap, "gh", return_value=pages), patch.object(pr_overlap, "REPO", "owner/project", create=True):
            prs, lines = self.capture(pr_overlap.open_prs, "main")
        self.assertEqual(len(prs), 150)
        self.assertEqual(lines, ["pr_overlap: 150 open pull requests against main"])

    def test_fetch_reports_the_heads_fetched_after_each_batch(self):
        prs = {n: {"ref": f"refs/pr/{n}", "sha": f"{n:040x}"} for n in range(1, 251)}
        calls = []
        with patch.object(pr_overlap, "git", side_effect=lambda *args: calls.append(args) or (
                "f" * 40 + "\trefs/heads/main\n" if args[0] == "ls-remote" else "")), \
                patch.object(pr_overlap, "partial_clone_filter", return_value=""), \
                patch.object(pr_overlap, "REPO", "owner/project", create=True):
            _, lines = self.capture(pr_overlap.fetch, "main", prs)
        self.assertEqual(sum(call[0] == "fetch" for call in calls), 3)
        self.assertEqual(lines, [
            "pr_overlap: fetched 99/250 pull request heads",
            "pr_overlap: fetched 199/250 pull request heads",
            "pr_overlap: fetched 250/250 pull request heads",
        ])

    def test_fetch_without_pull_requests_still_reports_once(self):
        with patch.object(pr_overlap, "git", side_effect=lambda *args: "f" * 40 + "\trefs/heads/main\n"
                if args[0] == "ls-remote" else ""), patch.object(pr_overlap, "REPO", "owner/project", create=True):
            _, lines = self.capture(pr_overlap.fetch, "main", {})
        self.assertEqual(lines, ["pr_overlap: fetched 0/0 pull request heads"])

    def fake_remote(self, missing, pulls, fetched):
        def git(*args):
            if args[0] == "ls-remote":
                ref = args[-1]
                if ref == "refs/heads/main":
                    return "f" * 40 + "\trefs/heads/main\n"
                return pulls[ref] + "\t" + ref + "\n"
            shas = args[6:]
            if missing & set(shas):
                raise pr_overlap.subprocess.CalledProcessError(128, ["git", *args], stderr="did not send all necessary objects")
            fetched.extend(shas)
            return ""
        return git

    def test_fetch_compares_the_new_head_of_a_pull_request_pushed_during_the_run(self):
        prs = {n: {"ref": f"refs/pr/{n}", "sha": f"{n:040x}"} for n in range(1, 4)}
        moved = "e" * 40
        fetched = []
        git = self.fake_remote({f"{2:040x}"}, {"refs/pull/2/head": moved}, fetched)
        with patch.object(pr_overlap, "git", side_effect=git), patch.object(pr_overlap, "REPO", "owner/project", create=True):
            _, lines = self.capture(pr_overlap.fetch, "main", prs)
        self.assertEqual(prs[2]["sha"], moved)
        self.assertEqual(prs[2]["ref"], moved)
        self.assertEqual([prs[n]["ref"] for n in (1, 3)], [f"{1:040x}", f"{3:040x}"])
        self.assertEqual(set(fetched), {"f" * 40, f"{1:040x}", f"{3:040x}", moved})
        self.assertEqual(lines, [
            f"pr_overlap: pull request #2 moved from {f'{2:040x}'[:10]} to {moved[:10]} during this run; comparing {moved[:10]}",
            "pr_overlap: fetched 3/3 pull request heads",
        ])

    def test_fetch_uses_the_advertised_ref_after_an_unmoved_sha_fetch_fails(self):
        sha, ref = f"{2:040x}", "refs/pull/2/head"
        prs = {2: {"ref": "refs/pr/2", "sha": sha}}
        fetched = []
        git = self.fake_remote({sha}, {ref: sha}, fetched)
        with patch.object(pr_overlap, "git", side_effect=git), patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                patch.object(pr_overlap, "missing_commits", return_value=[]) as missing:
            self.capture(pr_overlap.fetch, "main", prs)
        missing.assert_called_once_with([sha])
        self.assertEqual(fetched, ["f" * 40, ref])
        self.assertEqual(prs[2]["ref"], sha)

    def test_fetch_fails_when_an_unmoved_head_cannot_be_fetched(self):
        sha, ref = f"{2:040x}", "refs/pull/2/head"
        prs = {2: {"ref": "refs/pr/2", "sha": sha}}
        git = self.fake_remote({sha, ref}, {ref: sha}, [])
        with patch.object(pr_overlap, "git", side_effect=git), patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                self.assertRaisesRegex(ValueError, f"cannot fetch the head {sha} of pull request #2"):
            self.capture(pr_overlap.fetch, "main", prs)

    def test_fetch_fails_when_the_fallback_does_not_supply_the_expected_commit(self):
        sha, ref = f"{2:040x}", "refs/pull/2/head"
        prs = {2: {"ref": "refs/pr/2", "sha": sha}}
        fetched = []
        git = self.fake_remote({sha}, {ref: sha}, fetched)
        with patch.object(pr_overlap, "git", side_effect=git), patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                patch.object(pr_overlap, "missing_commits", return_value=[sha]), \
                self.assertRaisesRegex(ValueError, f"cannot fetch the head {sha} of pull request #2"):
            self.capture(pr_overlap.fetch, "main", prs)
        self.assertIn(ref, fetched)
        self.assertEqual(prs[2]["ref"], "refs/pr/2")

    def test_fetch_still_fails_when_the_base_cannot_be_fetched(self):
        prs = {1: {"ref": "refs/pr/1", "sha": f"{1:040x}"}}
        git = self.fake_remote({"f" * 40}, {}, [])
        with patch.object(pr_overlap, "git", side_effect=git), patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                self.assertRaises(pr_overlap.subprocess.CalledProcessError):
            self.capture(pr_overlap.fetch, "main", prs)

    def test_fetch_with_existing_check_fetches_only_missing_commits(self):
        prs = {n: {"ref": f"refs/pr/{n}", "sha": f"{n:040x}"} for n in range(1, 151)}
        present = {f"{n:040x}" for n in range(1, 151) if n % 3}
        calls = []
        with patch.object(pr_overlap, "missing_commits", side_effect=lambda commits: [c for c in commits if c not in present]), \
                patch.object(pr_overlap, "git", side_effect=lambda *args: calls.append(args) or ""), \
                patch.object(pr_overlap, "REPO", "owner/project", create=True):
            _, lines = self.capture(pr_overlap.fetch_heads, "f" * 40, prs, True)
        fetched = [commit for call in calls for commit in call[6:]]
        self.assertEqual(fetched, ["f" * 40] + [f"{n:040x}" for n in range(1, 151) if n % 3 == 0])
        self.assertEqual(lines, ["pr_overlap: fetched 51/51 missing commits"])
        self.assertTrue(all(pr["ref"] == pr["sha"] for pr in prs.values()))

    def test_fetch_with_existing_check_skips_fetch_when_nothing_is_missing(self):
        prs = {1: {"ref": "refs/pr/1", "sha": "1" * 40}}
        calls = []
        with patch.object(pr_overlap, "missing_commits", return_value=[]), \
                patch.object(pr_overlap, "git", side_effect=lambda *args: calls.append(args) or ""), \
                patch.object(pr_overlap, "REPO", "owner/project", create=True):
            _, lines = self.capture(pr_overlap.fetch_heads, "f" * 40, prs, True)
        self.assertEqual(calls, [("rev-parse", "--is-shallow-repository")])
        self.assertEqual(lines, [])

    def test_a_partial_clone_fetches_with_its_filter(self):
        prs = {1: {"ref": "refs/pr/1", "sha": "1" * 40}, 2: {"ref": "refs/pr/2", "sha": "2" * 40}}
        config = {("config", "--get", "extensions.partialClone"): "origin\n",
                  ("config", "--get", "remote.origin.partialCloneFilter"): "blob:none\n"}
        fetches = []

        def git(*args):
            if args[0] == "rev-parse":
                return "false\n"
            if args in config:
                return config[args]
            fetches.append(args)
            if len(fetches) == 1:
                raise pr_overlap.subprocess.CalledProcessError(1, ["git", *args])
            return ""

        with patch.object(pr_overlap, "git", side_effect=git), \
                patch.object(pr_overlap, "REPO", "owner/project", create=True):
            self.capture(pr_overlap.fetch_heads, "f" * 40, prs)
        self.assertEqual(len(fetches), 4)
        self.assertTrue(all("--filter=blob:none" in call for call in fetches), fetches)

    def test_a_partial_clone_fetches_a_moved_head_with_its_filter(self):
        prs = {1: {"ref": "refs/pr/1", "sha": "1" * 40}}
        config = {("config", "--get", "extensions.partialClone"): "origin\n",
                  ("config", "--get", "remote.origin.partialCloneFilter"): "blob:none\n"}
        fetches = []

        def git(*args):
            if args[0] == "rev-parse":
                return "false\n"
            if args in config:
                return config[args]
            if args[0] == "ls-remote":
                return "9" * 40 + "\trefs/pull/1/head\n"
            fetches.append(args)
            if "9" * 40 not in args and "f" * 40 not in args or len(fetches) == 1:
                raise pr_overlap.subprocess.CalledProcessError(1, ["git", *args])
            return ""

        with patch.object(pr_overlap, "git", side_effect=git), \
                patch.object(pr_overlap, "REPO", "owner/project", create=True):
            self.capture(pr_overlap.fetch_heads, "f" * 40, prs)
        self.assertEqual(prs[1]["sha"], "9" * 40)
        self.assertEqual(fetches[-1][-1], "9" * 40)
        self.assertTrue(all("--filter=blob:none" in call for call in fetches), fetches)

    def test_a_full_clone_fetches_without_a_filter(self):
        prs = {1: {"ref": "refs/pr/1", "sha": "1" * 40}}
        fetches = []

        def git(*args):
            if args[0] == "rev-parse":
                return "false\n"
            if args[0] == "config":
                raise pr_overlap.subprocess.CalledProcessError(1, ["git", *args])
            fetches.append(args)
            return ""

        with patch.object(pr_overlap, "git", side_effect=git), \
                patch.object(pr_overlap, "REPO", "owner/project", create=True):
            self.capture(pr_overlap.fetch_heads, "f" * 40, prs)
        self.assertEqual(fetches, [("fetch", "--no-write-fetch-head", "--no-tags", "--no-recurse-submodules", "-q", "https://github.com/owner/project.git", "f" * 40, "1" * 40)])

    def test_unshallow_keeps_the_partial_clone_filter_when_head_objects_are_cached(self):
        base = "f" * 40
        with patch.object(pr_overlap, "git", side_effect=["true\n", "", "false\n"]) as git, \
                patch.object(pr_overlap, "partial_clone_filter", return_value="blob:none"), \
                patch.object(pr_overlap, "missing_commits", return_value=[]), \
                patch.object(pr_overlap, "REPO", "owner/project", create=True):
            self.capture(pr_overlap.fetch_heads, base, {}, True)
        self.assertEqual(git.call_args_list[1].args, (
            "fetch", "--unshallow", "--no-recurse-submodules", "--no-write-fetch-head",
            "--no-tags", "-q", "--filter=blob:none", "https://github.com/owner/project.git", base,
        ))
        self.assertEqual(git.call_args_list[-1].args, ("rev-parse", "--is-shallow-repository"))

    def test_detects_a_promisor_remote_without_the_partial_clone_extension(self):
        with tempfile.TemporaryDirectory() as directory:
            subprocess.run(["git", "init", "-q", directory], check=True)
            with patch.object(pr_overlap, "_repository_root", return_value=Path(directory)):
                pr_overlap.git("config", "--local", "remote.origin.promisor", "false")
                pr_overlap.git("config", "--local", "remote.origin.partialCloneFilter", "tree:0")
                self.assertEqual(pr_overlap.partial_clone_filter(), "")
                pr_overlap.git("config", "--local", "remote.up.stream.promisor", "yes")
                self.assertEqual(pr_overlap.partial_clone_filter(), "")
                pr_overlap.git("config", "--local", "remote.up.stream.partialCloneFilter", "blob:none")
                self.assertEqual(pr_overlap.partial_clone_filter(), "blob:none")

    def test_missing_commits_reports_only_commits_absent_from_the_repository(self):
        with tempfile.TemporaryDirectory() as directory:
            environment = dict(os.environ, GIT_AUTHOR_NAME="t", GIT_AUTHOR_EMAIL="t@t", GIT_COMMITTER_NAME="t", GIT_COMMITTER_EMAIL="t@t")
            subprocess.run(["git", "init", "-q", directory], check=True, env=environment)
            subprocess.run(["git", "-C", directory, "commit", "-q", "--allow-empty", "-m", "x"], check=True, env=environment)
            head = subprocess.run(["git", "-C", directory, "rev-parse", "HEAD"], check=True, capture_output=True, text=True).stdout.strip()
            tree = subprocess.run(["git", "-C", directory, "rev-parse", "HEAD^{tree}"], check=True, capture_output=True, text=True).stdout.strip()
            absent = "0123456789abcdef" * 2 + "01234567"
            with patch.object(pr_overlap, "_repository_root", return_value=Path(directory)):
                self.assertEqual(pr_overlap.missing_commits([head, absent, tree]), [absent, tree])

    def holds_without_fetching(self, repository, commit):
        return subprocess.run(["git", "-C", str(repository), "cat-file", "-e", commit],
                              env=dict(os.environ, GIT_NO_LAZY_FETCH="1"), capture_output=True).returncode == 0

    def test_missing_commits_leaves_a_promised_commit_on_the_remote(self):
        with tempfile.TemporaryDirectory() as directory:
            environment = dict(os.environ, GIT_AUTHOR_NAME="t", GIT_AUTHOR_EMAIL="t@t", GIT_COMMITTER_NAME="t", GIT_COMMITTER_EMAIL="t@t")
            server = Path(directory) / "server"
            clone = Path(directory) / "clone"
            probe = Path(directory) / "probe"
            subprocess.run(["git", "init", "-q", str(server)], check=True, env=environment)
            subprocess.run(["git", "-C", str(server), "config", "uploadpack.allowFilter", "true"], check=True)
            subprocess.run(["git", "-C", str(server), "config", "uploadpack.allowAnySHA1InWant", "true"], check=True)
            subprocess.run(["git", "-C", str(server), "commit", "-q", "--allow-empty", "-m", "first"], check=True, env=environment)
            for repository in (clone, probe):
                subprocess.run(["git", "clone", "-q", "--filter=blob:none", server.as_uri(), str(repository)], check=True, env=environment)
            subprocess.run(["git", "-C", str(server), "commit", "-q", "--allow-empty", "-m", "second"], check=True, env=environment)
            first, second = subprocess.run(["git", "-C", str(server), "rev-parse", "HEAD~1", "HEAD"], check=True, capture_output=True, text=True).stdout.split()
            if self.holds_without_fetching(probe, second):
                self.skipTest("this Git ignores GIT_NO_LAZY_FETCH")
            promisor = subprocess.run(["git", "-C", str(clone), "config", "remote.origin.promisor"], capture_output=True, text=True).stdout.strip()
            self.assertEqual(promisor, "true")
            with patch.object(pr_overlap, "_repository_root", return_value=clone):
                self.assertEqual(pr_overlap.missing_commits([first, second]), [second])
            self.assertFalse(self.holds_without_fetching(clone, second))

    def test_missing_commits_fetches_everything_when_git_fails(self):
        with patch.object(pr_overlap.subprocess, "run", side_effect=OSError("no git")), \
                patch.object(pr_overlap, "_repository_root", return_value=Path(".")):
            self.assertEqual(pr_overlap.missing_commits(["a" * 40, "b" * 40]), ["a" * 40, "b" * 40])


    def fake_scan(self, pr):
        pr.update(files=set(pr.get("files_on_scan", ())), added=set(), exports=set(), tree="tree")

    def test_branch_run_reports_probing_and_merging(self):
        prs = {0: {"ref": "branch", "files_on_scan": {"shared.txt"}}}
        prs.update({n: {"ref": f"refs/pr/{n}"} for n in range(1, 251)})

        def fake_probe(pr, bases=None, prefetched=None):
            number = int(pr["ref"].rsplit("/", 1)[1])
            return ({"shared.txt"} if number % 25 == 0 else {"other.txt"}), (set(), {}), set()

        with patch.object(pr_overlap, "scan", side_effect=self.fake_scan), patch.object(pr_overlap, "probe", side_effect=fake_probe), \
                patch.object(pr_overlap, "diff_many", side_effect=lambda pairs, *options: [""] * len(pairs)), \
                patch.object(pr_overlap, "git", return_value="shared.txt\0other.txt\0"):
            _, lines = self.capture(pr_overlap.scan_all, prs, 2)
        self.assertEqual(lines, [
            "pr_overlap: probed 100/250 pull requests, 4 share files or exports with the branch",
            "pr_overlap: probed 200/250 pull requests, 8 share files or exports with the branch",
            "pr_overlap: probed 250/250 pull requests, 10 share files or exports with the branch",
            "pr_overlap: merged 10/10 pull requests into the base",
        ])

    def test_full_run_reports_every_hundred_merges(self):
        prs = {n: {"ref": f"refs/pr/{n}"} for n in range(1, 151)}
        with patch.object(pr_overlap, "scan", side_effect=self.fake_scan):
            _, lines = self.capture(pr_overlap.scan_all, prs, 2)
        self.assertEqual(lines, [
            "pr_overlap: merged 100/150 pull requests into the base",
            "pr_overlap: merged 150/150 pull requests into the base",
        ])

if __name__ == "__main__":
    unittest.main()
