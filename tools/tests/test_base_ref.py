import contextlib
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import base_ref


@contextlib.contextmanager
def c_locale():
    saved = os.environ.get("LC_ALL")
    os.environ["LC_ALL"] = "C"
    try:
        yield
    finally:
        if saved is None:
            os.environ.pop("LC_ALL", None)
        else:
            os.environ["LC_ALL"] = saved


class BaseRefTests(unittest.TestCase):
    def test_silent_fatal_git_error_reports_the_exit_status(self):
        failures = [subprocess.CompletedProcess([], 1, "", ""),
                    subprocess.CompletedProcess([], 128, "", " \t\n"),
                    subprocess.CompletedProcess([], 0, "local-main\n", "")]
        with patch("base_ref.subprocess.run", side_effect=failures) as probe:
            with self.assertRaises(ValueError) as caught:
                base_ref.resolve(self.repo)
        self.assertIn(str(self.repo.resolve()), str(caught.exception))
        self.assertIn("exit status 128", str(caught.exception))
        self.assertEqual(probe.call_count, 2)

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.repo = Path(directory.name)
        self.git("init", "-q", "-b", "fixture")

    def git(self, *arguments):
        environment = {**os.environ, "GIT_CONFIG_NOSYSTEM": "1"}
        result = subprocess.run(["git", "-C", str(self.repo), "-c", "user.name=Base Ref Test",
                                 "-c", "user.email=test@example.com", "-c", "commit.gpgsign=false", *arguments],
                                capture_output=True, text=True, check=True, env=environment)
        return result.stdout.strip()

    def commit(self, subject):
        self.git("commit", "-q", "--allow-empty", "-m", subject)
        return self.git("rev-parse", "HEAD")

    def point(self, ref, commit=None):
        if commit is None:
            self.git("update-ref", "-d", ref)
        else:
            self.git("update-ref", ref, commit)

    def test_upstream_main_is_preferred_over_a_stale_origin_main(self):
        stale = self.commit("first")
        current = self.commit("second")
        self.point("refs/remotes/origin/main", stale)
        self.point("refs/remotes/upstream/main", current)
        self.point("refs/heads/main", current)
        self.assertEqual(base_ref.resolve(self.repo), "refs/remotes/upstream/main")

    def test_origin_main_is_used_without_an_upstream_remote(self):
        commit = self.commit("first")
        self.point("refs/remotes/origin/main", commit)
        self.point("refs/heads/main", commit)
        self.assertEqual(base_ref.resolve(self.repo), "refs/remotes/origin/main")

    def test_local_main_is_the_last_resort(self):
        commit = self.commit("first")
        self.point("refs/heads/main", commit)
        self.assertEqual(base_ref.resolve(self.repo), "refs/heads/main")

    def test_tag_cannot_shadow_remote_branch(self):
        stale = self.commit("stale tag")
        current = self.commit("current branch")
        self.point("refs/tags/origin/main", stale)
        self.point("refs/remotes/origin/main", current)
        base = base_ref.resolve(self.repo)
        self.assertEqual(self.git("rev-parse", base), current)

    def test_an_explicit_base_is_returned_unchecked(self):
        self.commit("first")
        self.assertEqual(base_ref.resolve(self.repo, "release/1.0"), "release/1.0")

    def test_fatal_git_error_is_distinct_from_missing_refs(self):
        outside = self.repo / "outside"
        outside.mkdir()
        (outside / ".git").write_text("invalid gitdir\n", encoding="utf-8")
        with c_locale(), self.assertRaisesRegex(ValueError, "Git could not resolve the base branch:.*fatal:"):
            base_ref.resolve(outside)

    def test_no_base_branch_names_every_candidate(self):
        self.commit("first")
        with self.assertRaises(ValueError) as caught:
            base_ref.resolve(self.repo)
        self.assertIn(str(self.repo.resolve()), str(caught.exception))
        for candidate in base_ref.CANDIDATES:
            self.assertIn(candidate, str(caught.exception))

    def test_no_base_branch_resolves_a_relative_repository_path(self):
        self.commit("first")
        previous = os.getcwd()
        try:
            os.chdir(self.repo.parent)
            with self.assertRaises(ValueError) as caught:
                base_ref.resolve(self.repo.name)
        finally:
            os.chdir(previous)
        self.assertIn(str(self.repo.resolve()), str(caught.exception))


class ResolveTests(unittest.TestCase):
    def make_repo(self, directory):
        subprocess.run(['git', '-C', directory, 'init', '-q'], check=True)
        subprocess.run(['git', '-C', directory, '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', 'commit', '-q', '--allow-empty', '-m', 'base'], check=True)
        subprocess.run(['git', '-C', directory, 'branch', '-q', '-M', 'main'], check=True)

    def test_resolve_returns_a_given_name_unchanged(self):
        self.assertEqual(base_ref.resolve(Path('.'), 'release-1'), 'release-1')

    def test_resolve_picks_main_when_no_upstream_ref_exists(self):
        with tempfile.TemporaryDirectory() as directory:
            self.make_repo(directory)
            self.assertEqual(base_ref.resolve(Path(directory)), 'refs/heads/main')

    def test_resolve_refuses_a_repository_with_no_base_branch(self):
        with tempfile.TemporaryDirectory() as directory:
            subprocess.run(['git', '-C', directory, 'init', '-q'], check=True)
            with self.assertRaisesRegex(ValueError, 'no base branch found'):
                base_ref.resolve(Path(directory))


if __name__ == "__main__":
    unittest.main()
