from pathlib import Path
import contextlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import types
import unittest
import unittest.mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import check_main_sync

TOOL = Path(__file__).resolve().parents[1] / "check_main_sync.py"
IDENTITY = {
    "GIT_AUTHOR_NAME": "t", "GIT_AUTHOR_EMAIL": "t@example.com",
    "GIT_COMMITTER_NAME": "t", "GIT_COMMITTER_EMAIL": "t@example.com",
}


class Repo:
    def __init__(self, path, template=None):
        self.path = path
        if template is not None:
            shutil.copytree(template, path, symlinks=True, dirs_exist_ok=True)
            return
        self.git("init", "-q", "-b", "main")
        self.write("shared.txt", "one\ntwo\nthree\n")
        self.write("other.txt", "x\n")
        self.commit("initial")

    def git(self, *args):
        subprocess.run(["git", "-c", "tag.gpgsign=false", "-c", "maintenance.auto=false", "-C", str(self.path), *args], check=True, capture_output=True, env={**os.environ, **IDENTITY})

    def write(self, name, text):
        (self.path / name).write_text(text, encoding="utf-8")

    def commit(self, message):
        self.git("add", "-A")
        self.git("commit", "-q", "-m", message)

    def merge_pull(self, number, branch):
        self.git("merge", "--no-ff", "-q", "-m", f"Merge pull request #{number} from someone/{branch}", branch)


def run_tool(path, *args):
    return subprocess.run(
        [sys.executable, str(TOOL), "--repo", str(path), "--base", "main", *args],
        capture_output=True,
        encoding="utf-8",
        env={**os.environ, "PYTHONIOENCODING": "utf-8"},
    )


class CheckMainSyncFixture(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(directory.cleanup)
        cls.template = Repo(Path(directory.name)).path

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.repo = Repo(Path(self.directory.name), self.template)


    def tearDown(self):
        self.directory.cleanup()


    def branch(self, name):
        self.repo.git("checkout", "-q", "-b", name)


    def check_squash_merge(self, conflict):
        self.branch("feature")
        self.repo.write("shared.txt", "one\nmine\nthree\n" if conflict else "zero\none\ntwo\nthree\n")
        self.repo.commit("feature edit")
        self.repo.git("checkout", "-q", "main")
        self.repo.git("checkout", "-q", "-b", "theirs")
        self.repo.write("shared.txt", "one\ntheirs\nthree\n" if conflict else "one\ntwo\nthree\nfour\n")
        self.repo.commit("their edit")
        self.repo.git("checkout", "-q", "main")
        self.repo.git("merge", "--squash", "-q", "theirs")
        self.repo.commit("fix(test): change the shared file (#4242)")
        revision = check_main_sync.git(self.repo.path, "rev-parse", "--short", "main").stdout.strip()
        data = check_main_sync.report(self.repo.path, "main", "feature")
        self.assertEqual(data["pulls"], {4242: revision})
        self.assertEqual(data["shared"], ["shared.txt"])
        self.assertEqual(data["conflicts"], ["shared.txt"] if conflict else [])
        for strict in ((False,) if conflict else (False, True)):
            with self.subTest(strict=strict):
                result = run_tool(self.repo.path, "--head", "feature", *(["--strict"] if strict else []))
                self.assertEqual(result.returncode, 1 if conflict or strict else 0, result.stderr)
                self.assertIn("merge: CONFLICT" if conflict else "merge: clean", result.stdout)
                self.assertIn("merged pull requests that touched them: #4242", result.stdout)
                self.assertNotIn("Traceback", result.stderr)


    def check_unicode_output(self, conflict):
        name = "sp ace \u00e9 \u6e2c \U0001f680.txt"
        self.repo.write(name, "one\ntwo\nthree\n")
        self.repo.commit("add unicode path")
        self.branch("feature")
        self.repo.write(name, "one\nmine\nthree\n" if conflict else "zero\none\ntwo\nthree\n")
        self.repo.commit("feature edit")
        self.repo.git("checkout", "-q", "main")
        self.repo.git("checkout", "-q", "-b", "theirs")
        self.repo.write(name, "one\ntheirs\nthree\n" if conflict else "one\ntwo\nthree\nfour\n")
        self.repo.commit("their edit")
        self.repo.git("checkout", "-q", "main")
        self.repo.merge_pull(9, "theirs")
        expected = {"ascii": r"sp ace \xe9 \u6e2c \U0001f680.txt",
                    "cp1252": "sp ace \u00e9 " + r"\u6e2c \U0001f680.txt",
                    "utf-8": name}
        for encoding, shown in expected.items():
            for strict in ((False,) if conflict else (False, True)):
                with self.subTest(encoding=encoding, strict=strict):
                    result = subprocess.run([sys.executable, str(TOOL), "--repo", str(self.repo.path),
                                             "--base", "main", "--head", "feature", *(["--strict"] if strict else [])],
                                            capture_output=True, text=True, encoding=encoding,
                                            env={**os.environ, "PYTHONIOENCODING": encoding + ":strict"})
                    self.assertEqual(result.returncode, 1 if conflict or strict else 0, result.stderr)
                    self.assertIn("merge: CONFLICT" if conflict else "merge: clean", result.stdout)
                    self.assertIn(f"  {shown}\n", result.stdout.replace("\r", ""))
                    self.assertIn("merged pull requests that touched them: #9", result.stdout)
                    self.assertNotIn("Traceback", result.stderr)



class ClosedPipeTests(CheckMainSyncFixture):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        self.branch("feature")
        self.repo.write("new.txt", "x\n")
        self.repo.commit("feature edit")
        for options in ([], ["--json"]):
            with self.subTest(options=options):
                read_fd, write_fd = os.pipe()
                os.close(read_fd)
                try:
                    result = subprocess.run(
                        [sys.executable, str(TOOL), "--repo", str(self.repo.path), "--base", "main", "--head", "feature", *options],
                        stdout=write_fd, stderr=subprocess.PIPE,
                        env={**os.environ, **IDENTITY, "PYTHONIOENCODING": "utf-8"})
                finally:
                    os.close(write_fd)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stderr, b"")


class CheckMainSyncTests(CheckMainSyncFixture):
    def test_branch_level_with_main_is_clean_and_not_behind(self):
        self.branch("feature")
        self.repo.write("other.txt", "y\n")
        self.repo.commit("feature change")
        data = check_main_sync.report(self.repo.path, "main", "feature")
        self.assertEqual((data["behind"], data["ahead"], data["conflicts"], data["shared"]), (0, 1, [], []))
        self.assertEqual(run_tool(self.repo.path, "--head", "feature", "--strict").returncode, 0)


    def test_paths_named_like_revisions_do_not_confuse_the_report(self):
        self.branch("feature")
        self.repo.write("other.txt", "y\n")
        self.repo.commit("feature change")
        for name in ("main", "feature", "feature..main", "main..feature"):
            self.repo.write(name, "path matching a revision\n")
        result = run_tool(self.repo.path, "--head", "feature", "--strict")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("1 ahead and 0 behind main", result.stdout)
        self.assertIn("merge: clean", result.stdout)


    def test_main_with_explicit_argv(self):
        self.branch("feature")
        self.repo.write("other.txt", "y\n")
        self.repo.commit("feature change")
        with contextlib.redirect_stdout(io.StringIO()):
            code = check_main_sync.main(["--repo", str(self.repo.path), "--base", "main", "--head", "feature"])
        self.assertEqual(code, 0)


    def test_behind_main_is_reported_and_only_fails_when_strict(self):
        self.branch("feature")
        self.repo.write("other.txt", "y\n")
        self.repo.commit("feature change")
        self.repo.git("checkout", "-q", "main")
        self.repo.write("extra.txt", "new\n")
        self.repo.commit("main moves")
        relaxed = run_tool(self.repo.path, "--head", "feature")
        strict = run_tool(self.repo.path, "--head", "feature", "--strict")
        self.assertEqual(relaxed.returncode, 0, relaxed.stderr)
        self.assertIn("1 ahead and 1 behind main", relaxed.stdout)
        self.assertIn("merge: clean", relaxed.stdout)
        self.assertEqual(strict.returncode, 1)


    def test_conflict_names_the_file_and_the_merged_pull_request(self):
        self.branch("feature")
        self.repo.write("shared.txt", "one\nmine\nthree\n")
        self.repo.commit("feature edit")
        self.repo.git("checkout", "-q", "main")
        self.repo.git("checkout", "-q", "-b", "theirs")
        self.repo.write("shared.txt", "one\ntheirs\nthree\n")
        self.repo.commit("their edit")
        self.repo.git("checkout", "-q", "main")
        self.repo.merge_pull(4242, "theirs")
        result = run_tool(self.repo.path, "--head", "feature")
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn("merge: CONFLICT in 1 file(s)", result.stdout)
        self.assertIn("  shared.txt", result.stdout)
        self.assertIn("merged pull requests that touched them: #4242", result.stdout)


    def test_files_changed_on_both_sides_are_listed_when_the_merge_is_clean(self):
        self.branch("feature")
        self.repo.write("shared.txt", "zero\none\ntwo\nthree\n")
        self.repo.commit("feature edit")
        self.repo.git("checkout", "-q", "main")
        self.repo.git("checkout", "-q", "-b", "theirs")
        self.repo.write("shared.txt", "one\ntwo\nthree\nfour\n")
        self.repo.commit("their edit")
        self.repo.git("checkout", "-q", "main")
        self.repo.merge_pull(77, "theirs")
        result = run_tool(self.repo.path, "--head", "feature")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("merge: clean", result.stdout)
        self.assertIn("1 file(s) changed on both sides", result.stdout)
        self.assertIn("#77", result.stdout)



class CheckMainSyncHistoryTests(CheckMainSyncFixture):
    def test_clean_squash_merge_names_the_pull_request(self):
        self.check_squash_merge(False)


    def test_conflicting_squash_merge_names_the_pull_request(self):
        self.check_squash_merge(True)


    def test_squash_subjects_with_unicode_separators_keep_pr_attribution(self):
        self.branch("feature")
        self.repo.write("shared.txt", "feature change\n")
        self.repo.commit("feature change")
        self.repo.git("checkout", "-q", "main")
        expected = {}
        for number, separator in zip((2424, 2425, 2426), ("\u2028", "\u0085", "\u2029")):
            branch = f"theirs-{number}"
            self.repo.git("checkout", "-q", "-b", branch)
            self.repo.write("shared.txt", f"upstream change {number}\n")
            self.repo.commit(f"change {number}")
            self.repo.git("checkout", "-q", "main")
            self.repo.git("merge", "--squash", "-q", branch)
            self.repo.commit(f"first{separator}second (#{number})")
            expected[number] = check_main_sync.git(self.repo.path, "rev-parse", "--short", "main").stdout.strip()

        self.repo.write("other.txt", "unrelated commit\n")
        self.repo.commit("unrelated commit")
        self.repo.git("checkout", "-q", "-b", "conventional")
        self.repo.write("shared.txt", "conventional change\n")
        self.repo.commit("conventional change")
        self.repo.git("checkout", "-q", "main")
        self.repo.merge_pull(2427, "conventional")
        expected[2427] = check_main_sync.git(self.repo.path, "rev-parse", "--short", "main").stdout.strip()

        mergebase = check_main_sync.git(self.repo.path, "merge-base", "main", "feature").stdout.strip()
        found = check_main_sync.merged_pull_requests(self.repo.path, mergebase, "main", ["shared.txt"])
        self.assertEqual(found, expected)


    def test_squash_numbers_must_end_the_subject_and_touch_shared_paths(self):
        self.branch("feature")
        self.repo.write("shared.txt", "zero\none\ntwo\nthree\n")
        self.repo.commit("feature edit")
        self.repo.git("checkout", "-q", "main")
        self.repo.write("shared.txt", "one\ntwo\nthree\nfour\n")
        self.repo.commit("fix(test): reference (#13) without merging it")
        self.assertEqual(check_main_sync.report(self.repo.path, "main", "feature")["pulls"], {})
        self.repo.write("shared.txt", "one\ntwo\nthree\nfour\nfive\n")
        self.repo.commit("fix(test): mention (#13) but merge (#4242)")
        squash_revision = check_main_sync.git(self.repo.path, "rev-parse", "--short", "main").stdout.strip()
        self.repo.write("shared.txt", "one\ntwo\nthree\nfour\nfive\nsix\n")
        self.repo.commit('fix(test): revert "Merge pull request #13 from team/old" (#4243)')
        quoted_revision = check_main_sync.git(self.repo.path, "rev-parse", "--short", "main").stdout.strip()
        self.repo.write("other.txt", "unrelated\n")
        self.repo.commit("fix(test): an unrelated pull request (#9000)")
        self.assertEqual(
            check_main_sync.report(self.repo.path, "main", "feature")["pulls"],
            {4242: squash_revision, 4243: quoted_revision},
        )


    def test_criss_cross_histories_mark_shared_paths_ambiguous_in_both_directions(self):
        self.branch("left")
        self.repo.write("left.txt", "left\n")
        self.repo.commit("left side")
        self.repo.git("checkout", "-q", "main")
        self.repo.git("checkout", "-q", "-b", "right")
        self.repo.write("right.txt", "right\n")
        self.repo.commit("right side")

        self.repo.git("checkout", "-q", "left")
        self.repo.git("checkout", "-q", "-b", "left-merge")
        self.repo.git("merge", "--no-ff", "-q", "-m", "merge right into left", "right")
        self.repo.git("checkout", "-q", "right")
        self.repo.git("checkout", "-q", "-b", "right-merge")
        self.repo.git("merge", "--no-ff", "-q", "-m", "merge left into right", "left")

        forward = check_main_sync.report(self.repo.path, "left-merge", "right-merge")
        reverse = check_main_sync.report(self.repo.path, "right-merge", "left-merge")
        mergebases = check_main_sync.git(self.repo.path, "merge-base", "--all", "left-merge", "right-merge").stdout.splitlines()
        for report in (forward, reverse):
            self.assertEqual(report["mergebases"], sorted(mergebases))
            self.assertTrue(report["mergebase_ambiguous"])
            self.assertIsNone(report["mergebase"])
            self.assertEqual((report["ahead"], report["behind"], report["conflicts"]), (1, 1, []))
            self.assertIsNone(report["shared"])
            self.assertTrue(report["shared_ambiguous"])
            self.assertIsNone(report["pulls"])
            self.assertTrue(report["pulls_ambiguous"])

        text = check_main_sync.render(forward)
        self.assertIn("multiple merge bases", text)
        self.assertIn("merge: clean", text)
        self.assertIn("shared paths and merged PR attribution are ambiguous", text)
        self.assertNotIn("file(s) changed on both sides", text)
        strict = run_tool(self.repo.path, "--base", "left-merge", "--head", "right-merge", "--strict")
        self.assertEqual(strict.returncode, 1, strict.stderr)
        self.assertIn("merge: clean", strict.stdout)



class CheckMainSyncPathTests(CheckMainSyncFixture):
    def test_worktree_root_keeps_trailing_space_reported_by_git(self):
        root = str(self.repo.path) + " "
        original_git = check_main_sync.git

        def git(repo, *args, **kwargs):
            if args == ("rev-parse", "--show-toplevel"):
                return types.SimpleNamespace(stdout=root + "\n")
            self.assertEqual(repo, root)
            return original_git(self.repo.path, *args, **kwargs)

        with unittest.mock.patch.object(check_main_sync, "git", side_effect=git):
            result = check_main_sync.report(self.repo.path, "main", "HEAD")
        self.assertEqual((result["ahead"], result["behind"]), (0, 0))

    def test_a_subdirectory_reports_the_same_conflicts_and_pull_requests(self):
        (self.repo.path / "docs").mkdir()
        self.repo.write("docs/notes.txt", "x\n")
        self.repo.commit("add docs")
        self.branch("feature")
        self.repo.write("shared.txt", "one\nmine\nthree\n")
        self.repo.commit("feature edit")
        self.repo.git("checkout", "-q", "main")
        self.repo.git("checkout", "-q", "-b", "theirs")
        self.repo.write("shared.txt", "one\ntheirs\nthree\n")
        self.repo.commit("their edit")
        self.repo.git("checkout", "-q", "main")
        self.repo.merge_pull(77, "theirs")
        from_root = check_main_sync.report(self.repo.path, "main", "feature")
        self.assertEqual((from_root["conflicts"], from_root["pulls"].keys()), (["shared.txt"], {77}))
        self.assertEqual(check_main_sync.report(self.repo.path / "docs", "main", "feature"), from_root)
        result = run_tool(self.repo.path / "docs", "--head", "feature")
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(result.stdout, run_tool(self.repo.path, "--head", "feature").stdout)


    def test_paths_with_spaces_and_unicode_are_reported_verbatim(self):
        name = "sp ace \u00e9.txt"
        self.repo.write(name, "one\ntwo\n")
        self.repo.commit("add")
        self.branch("feature")
        self.repo.write(name, "one\nmine\n")
        self.repo.commit("feature edit")
        self.repo.git("checkout", "-q", "main")
        self.repo.git("checkout", "-q", "-b", "theirs")
        self.repo.write(name, "one\ntheirs\n")
        self.repo.commit("their edit")
        self.repo.git("checkout", "-q", "main")
        self.repo.merge_pull(9, "theirs")
        result = run_tool(self.repo.path, "--head", "feature")
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn(f"  {name}\n", result.stdout.replace("\r", ""))
        self.assertIn("#9", result.stdout)

    @unittest.skipIf(sys.platform == "win32", "Windows filenames cannot contain carriage returns")
    def test_carriage_return_in_path_is_preserved_in_json(self):
        name = "line\rbreak.txt"
        self.repo.write(name, "original\n")
        self.repo.commit("add file")
        self.branch("feature")
        self.repo.write(name, "feature\n")
        self.repo.commit("feature edit")
        self.repo.git("checkout", "-q", "main")
        self.repo.write(name, "upstream\n")
        self.repo.commit("upstream edit (#77)")

        result = run_tool(self.repo.path, "--head", "feature", "--json")
        self.assertEqual(result.returncode, 1, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report["conflicts"], [name])
        self.assertEqual(report["shared"], [name])
        self.assertEqual(set(report["pulls"]), {"77"})

    def test_merged_pull_history_treats_shared_names_as_literal_paths(self):
        import importlib.util
        spec = importlib.util.spec_from_file_location("check_main_sync", TOOL)
        tool = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(tool)
        self.repo.write("item[1].txt", "initial")
        self.repo.write("item1.txt", "initial")
        self.repo.commit("literal baseline")
        self.repo.git("tag", "literal-base")
        self.repo.write("item[1].txt", "literal change")
        self.repo.commit("literal change (#70001)")
        self.repo.write("item1.txt", "lookalike change")
        self.repo.commit("lookalike change (#70002)")
        found = tool.merged_pull_requests(self.repo.path, "literal-base", "HEAD", ["item[1].txt"])
        self.assertEqual(set(found), {70001})

    def test_merged_pull_history_survives_a_shared_path_list_longer_than_one_command_line(self):
        paths = [f"many/file{index:03}.txt" for index in range(700)]
        (self.repo.path / "many").mkdir()
        for name in paths:
            self.repo.write(name, "initial")
        self.repo.commit("many baseline")
        self.repo.git("tag", "many-base")
        for name in paths:
            self.repo.write(name, "changed")
        self.repo.commit("change all files (#70003)")
        self.repo.write(paths[-1], "changed again")
        self.repo.commit("change the last file (#70004)")
        run = subprocess.run

        def limited_run(command, *args, **kwargs):
            if len(command) > 300:
                raise OSError(206, "The filename or extension is too long")
            return run(command, *args, **kwargs)

        with unittest.mock.patch.object(check_main_sync.subprocess, "run", limited_run):
            found = check_main_sync.merged_pull_requests(self.repo.path, "many-base", "HEAD", paths)
        self.assertEqual(list(found), [70004, 70003])

    def test_merged_pull_history_splits_long_shared_paths_by_command_line_length(self):
        self.repo.write("short.txt", "initial")
        self.repo.commit("long baseline")
        self.repo.git("tag", "long-base")
        self.repo.write("short.txt", "changed")
        self.repo.commit("change the short file (#70005)")
        run = subprocess.run

        def limited_run(command, *args, **kwargs):
            if len(subprocess.list2cmdline(command).encode("utf-16-le")) // 2 + 1 > 32767:
                raise OSError(206, "The filename or extension is too long")
            return run(command, *args, **kwargs)

        for filler in ("x" * 300, "😀" * 150):
            with self.subTest(filler=filler[:1]):
                paths = [f"missing/{index:03}/" + filler for index in range(190)] + ["short.txt"]
                with unittest.mock.patch.object(check_main_sync.subprocess, "run", limited_run):
                    found = check_main_sync.merged_pull_requests(self.repo.path, "long-base", "HEAD", paths)
                self.assertEqual(list(found), [70005])




class CheckMainSyncEncodingTests(CheckMainSyncFixture):
    def test_clean_unicode_report_preserves_exit_status_and_output_encoding(self):
        self.check_unicode_output(False)


    def test_conflicting_unicode_report_preserves_exit_status_and_output_encoding(self):
        self.check_unicode_output(True)



class CheckMainSyncGitTests(CheckMainSyncFixture):
    def test_unrelated_histories_are_an_error(self):
        self.repo.git("checkout", "-q", "--orphan", "island")
        self.repo.write("lone.txt", "x\n")
        self.repo.commit("island")
        result = run_tool(self.repo.path, "--head", "island")
        self.assertEqual(result.returncode, 2)
        self.assertIn("no common ancestor", result.stderr)
        self.assertIn(str(self.repo.path.resolve()).replace("\\", "/"), result.stderr.replace("\\", "/"))
        result = run_tool(self.repo.path, "--head", "missing")
        expected = subprocess.run(
            ["git", "-C", str(self.repo.path), "merge-base", "main", "missing"],
            capture_output=True,
            encoding="utf-8",
        ).stderr.strip()
        self.assertEqual(result.returncode, 2)
        self.assertIn(f"git merge-base failed: {expected}", result.stderr)
        self.assertIn(str(self.repo.path.resolve()).replace("\\", "/"), result.stderr.replace("\\", "/"))
        self.assertNotIn("no common ancestor", result.stderr)


    def test_git_without_write_tree_names_the_version_it_needs(self):
        def old_git(repo, *args, check=True):
            if args[0] == "version":
                return subprocess.CompletedProcess(["git", *args], 0, stdout="git version 2.30.0.windows.2\n", stderr="")
            return subprocess.CompletedProcess(["git", *args], 129, stdout="", stderr="usage: git merge-tree <base-tree> <branch1> <branch2>")

        with unittest.mock.patch.object(check_main_sync, "git", old_git):
            with self.assertRaisesRegex(RuntimeError, r"needs git 2\.38 or newer; this git is 2\.30$"):
                check_main_sync.conflicts(self.repo.path, "main", "HEAD")


    def test_missing_base_is_an_error_not_a_pass(self):
        result = subprocess.run([sys.executable, str(TOOL), "--repo", self.directory.name, "--base", "upstream/main"],
                                capture_output=True, text=True, encoding="utf-8",
                                env={**os.environ, "PYTHONIOENCODING": "utf-8"})
        self.assertEqual(result.returncode, 2)
        self.assertIn("no base ref found", result.stderr)
        self.assertIn(self.directory.name, result.stderr)


    def test_git_errors_name_the_repo(self):
        result = subprocess.run([sys.executable, str(TOOL), "--repo", str(self.repo.path), "--base", "upstream/main", "--fetch"],
                                capture_output=True, text=True, encoding="utf-8", timeout=15,
                                env={**os.environ, "PYTHONIOENCODING": "utf-8"})
        self.assertEqual(result.returncode, 2)
        self.assertIn(str(self.repo.path).replace("\\", "/"), result.stderr.replace("\\", "/"))
        self.assertIn("git fetch", result.stderr)
        self.assertNotIn("Traceback", result.stderr)

    def test_explicit_base_is_fetched_before_it_is_resolved(self):
        with tempfile.TemporaryDirectory() as other:
            subprocess.run(["git", "clone", "-q", self.directory.name, other], check=True, capture_output=True)
            self.repo.git("remote", "add", "upstream", other)
            result = subprocess.run([sys.executable, str(TOOL), "--repo", self.directory.name, "--base", "upstream/main", "--fetch"], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("merge: clean", result.stdout)


    def test_explicit_fetch_uses_its_destination_when_a_local_branch_shadows_it(self):
        with tempfile.TemporaryDirectory() as other:
            subprocess.run(["git", "clone", "-q", self.directory.name, other], check=True, capture_output=True)
            (Path(other) / "upstream.txt").write_text("new upstream commit\n", encoding="utf-8")
            subprocess.run(["git", "-C", other, "add", "upstream.txt"], check=True, capture_output=True)
            subprocess.run(["git", "-C", other, "commit", "-qm", "upstream change"], check=True,
                           capture_output=True, env={**os.environ, **IDENTITY})
            self.repo.git("remote", "add", "upstream", other)
            self.repo.git("branch", "upstream/main", "main")

            fetched = subprocess.run(
                [sys.executable, str(TOOL), "--repo", self.directory.name, "--base", "upstream/main", "--fetch", "--strict"],
                capture_output=True, text=True,
            )
            self.assertEqual(fetched.returncode, 1, fetched.stdout + fetched.stderr)
            self.assertIn("0 ahead and 1 behind upstream/main", fetched.stdout)

            local = subprocess.run(
                [sys.executable, str(TOOL), "--repo", self.directory.name, "--base", "refs/heads/upstream/main", "--strict"],
                capture_output=True, text=True,
            )
            self.assertEqual(local.returncode, 0, local.stdout + local.stderr)
            self.assertIn("0 ahead and 0 behind refs/heads/upstream/main", local.stdout)


    def test_default_base_is_fetched_before_it_is_resolved(self):
        with tempfile.TemporaryDirectory() as other:
            subprocess.run(["git", "clone", "-q", self.directory.name, other], check=True, capture_output=True)
            self.repo.git("remote", "add", "upstream", other)
            result = subprocess.run([sys.executable, str(TOOL), "--repo", self.directory.name, "--fetch"], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("merge: clean", result.stdout)

    def test_fetch_refuses_a_local_base_without_fetching(self):
        result = run_tool(self.repo.path, "--fetch")
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, "")
        self.assertIn("error: --fetch needs a remote-tracking base such as upstream/main", result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        self.assertFalse((self.repo.path / ".git" / "FETCH_HEAD").exists())

    def test_fetch_refreshes_base_excluded_from_remote_fetch_mapping(self):
        with tempfile.TemporaryDirectory() as other:
            subprocess.run(["git", "clone", "-q", self.directory.name, other], check=True, capture_output=True)
            (Path(other) / "upstream.txt").write_text("new upstream commit\n", encoding="utf-8")
            subprocess.run(["git", "-C", other, "add", "upstream.txt"], check=True, capture_output=True)
            subprocess.run(["git", "-C", other, "commit", "-qm", "upstream change"], check=True, capture_output=True,
                           env={**os.environ, **IDENTITY})
            self.repo.git("remote", "add", "-t", "other", "upstream", other)
            for options in ((), ("--base", "upstream/main"), ("--base", "refs/remotes/upstream/main")):
                with self.subTest(options=options):
                    self.repo.git("update-ref", "refs/remotes/upstream/main", "HEAD")
                    result = subprocess.run(
                        [sys.executable, str(TOOL), "--repo", self.directory.name, "--fetch", "--strict", *options],
                        capture_output=True, text=True,
                    )
                    self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
                    base = options[-1] if options else "refs/remotes/upstream/main"
                    self.assertIn(f"0 ahead and 1 behind {base}", result.stdout)

    def test_fetch_reports_main_when_a_submodule_remote_is_unavailable(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            dependency = root / "dependency"
            dependency.mkdir()
            Repo(dependency)
            self.repo.git("-c", "protocol.file.allow=always", "submodule", "add", "-q", str(dependency), "dep")
            self.repo.commit("add dependency")
            upstream = root / "upstream"
            self.repo.git("clone", "-q", ".", str(upstream))
            (upstream / "upstream.txt").write_text("new upstream commit\n", encoding="utf-8")
            self.repo.git("-C", str(upstream), "add", "upstream.txt")
            self.repo.git("-C", str(upstream), "commit", "-qm", "upstream change")
            self.repo.git("remote", "add", "upstream", str(upstream))
            self.repo.git("-C", "dep", "remote", "set-url", "origin", str(root / "missing"))
            self.repo.git("config", "fetch.recurseSubmodules", "true")

            result = run_tool(self.repo.path, "--base", "upstream/main", "--fetch", "--strict")

        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn("0 ahead and 1 behind upstream/main", result.stdout)


    def test_missing_git_executable_reports_usage_error_without_traceback(self):
        def missing_run(*args, **kwargs):
            raise FileNotFoundError(2, "No such file or directory: 'git'")

        stdout, stderr = io.StringIO(), io.StringIO()
        with unittest.mock.patch("subprocess.run", side_effect=missing_run), contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            with self.assertRaises(SystemExit) as raised:
                check_main_sync.main(["--repo", str(self.repo.path)])
        self.assertEqual(raised.exception.code, 2)
        self.assertIn("No such file or directory: 'git'", stderr.getvalue())
        self.assertNotIn("Traceback", stderr.getvalue())


class CheckMainSyncJsonTests(CheckMainSyncFixture):
    @unittest.skipIf(os.name == "nt", "Windows filenames cannot contain carriage returns")
    def test_json_preserves_carriage_returns_in_conflicting_paths(self):
        import json
        name = "shared\rpath.txt"
        self.repo.write(name, "original\n")
        self.repo.commit("add path with carriage return")
        self.branch("feature")
        self.repo.write(name, "feature\n")
        self.repo.commit("feature edit")
        self.repo.git("checkout", "-q", "main")
        self.repo.write(name, "main\n")
        self.repo.commit("main edit (#70004)")

        result = run_tool(self.repo.path, "--head", "feature", "--json")
        self.assertEqual(result.returncode, 1, result.stderr)
        data = json.loads(result.stdout)
        self.assertEqual(data["conflicts"], [name])
        self.assertEqual(data["shared"], [name])
        self.assertEqual(set(data["pulls"]), {"70004"})

    def test_json_reports_real_git_state_and_preserves_exit_status(self):
        import json
        self.branch("feature")
        self.repo.write("shared.txt", "feature\n")
        self.repo.commit("feature edit")
        self.repo.git("checkout", "-q", "main")
        clean = run_tool(self.repo.path, "--head", "feature", "--json")
        self.assertEqual(clean.returncode, 0, clean.stderr)
        data = json.loads(clean.stdout)
        self.assertEqual((data["ahead"], data["behind"], data["conflicts"], data["shared"], data["pulls"]), (1, 0, [], [], {}))
        self.repo.write("shared.txt", "main\n")
        self.repo.commit("main edit (#70003)")
        conflict = run_tool(self.repo.path, "--head", "feature", "--json")
        self.assertEqual(conflict.returncode, 1, conflict.stderr)
        data = json.loads(conflict.stdout)
        self.assertEqual((data["ahead"], data["behind"], data["conflicts"], data["shared"]), (1, 1, ["shared.txt"], ["shared.txt"]))
        self.assertEqual(set(data["pulls"]), {"70003"})
        strict = run_tool(self.repo.path, "--head", data["mergebase"], "--json", "--strict")
        self.assertEqual(strict.returncode, 1, strict.stderr)
        self.assertEqual(json.loads(strict.stdout)["conflicts"], [])


class RenderTests(unittest.TestCase):
    def data(self, conflicts):
        return {'head': 'h' * 9, 'ahead': 1, 'behind': 2, 'base': 'main', 'mergebase': 'a' * 40, 'conflicts': conflicts, 'shared': []}

    def test_render_reports_a_clean_merge(self):
        self.assertIn('merge: clean', check_main_sync.render(self.data([])))

    def test_render_lists_each_conflicting_file(self):
        text = check_main_sync.render(self.data(['f.txt']))
        self.assertIn('merge: CONFLICT in 1 file(s)', text)
        self.assertIn('  f.txt', text)


class GitListTests(unittest.TestCase):
    def make_repo(self, directory):
        import subprocess as sp
        sp.run(['git', '-C', directory, 'init', '-q'], check=True)
        (Path(directory) / 'a.txt').write_text('x', encoding='utf-8')
        sp.run(['git', '-C', directory, 'add', 'a.txt'], check=True)
        sp.run(['git', '-C', directory, '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', 'commit', '-q', '-m', 'base'], check=True)

    def test_lines_returns_each_non_empty_output_line(self):
        with tempfile.TemporaryDirectory() as directory:
            self.make_repo(directory)
            self.assertEqual(len(check_main_sync.lines(Path(directory), 'rev-list', 'HEAD')), 1)

    def test_names_returns_the_tracked_file_names(self):
        with tempfile.TemporaryDirectory() as directory:
            self.make_repo(directory)
            self.assertEqual(check_main_sync.names(Path(directory), 'ls-files', '-z'), ['a.txt'])


class ResolveBaseTests(unittest.TestCase):
    @staticmethod
    def fake_git(existing):
        calls = []

        def git(repo, *arguments, check=True):
            calls.append(arguments[-1])
            return types.SimpleNamespace(returncode=0 if arguments[-1] in {name + "^0" for name in existing} else 1)
        return git, calls

    def test_named_base_is_returned_when_it_resolves(self):
        git, calls = self.fake_git({"mine"})
        with unittest.mock.patch.object(check_main_sync, "git", git):
            self.assertEqual(check_main_sync.resolve_base(Path("."), "mine"), "mine")
        self.assertEqual(calls, ["mine^0"])

    def test_named_base_does_not_fall_back_to_the_defaults(self):
        git, _ = self.fake_git(set(check_main_sync.BASES))
        with unittest.mock.patch.object(check_main_sync, "git", git):
            with self.assertRaisesRegex(RuntimeError, r"no base ref found \(mine\)"):
                check_main_sync.resolve_base(Path("."), "mine")

    def test_first_resolving_default_wins(self):
        bases = list(check_main_sync.BASES)
        git, _ = self.fake_git(set(bases[1:]))
        with unittest.mock.patch.object(check_main_sync, "git", git):
            self.assertEqual(check_main_sync.resolve_base(Path("."), None), bases[1])

    def test_no_resolving_default_names_every_candidate(self):
        git, _ = self.fake_git(set())
        with unittest.mock.patch.object(check_main_sync, "git", git):
            with self.assertRaisesRegex(RuntimeError, ", ".join(map(re.escape, check_main_sync.BASES))):
                check_main_sync.resolve_base(Path("."), None)

    def test_upstream_main_beats_origin_head_when_upstream_head_unset(self):
        with tempfile.TemporaryDirectory() as directory:
            repo = Path(directory) / "repo"
            repo.mkdir()
            Repo(repo)
            subprocess.run(["git", "-C", str(repo), "update-ref", "refs/remotes/upstream/main", "HEAD"], check=True)
            subprocess.run(["git", "-C", str(repo), "update-ref", "refs/remotes/origin/fork-default", "HEAD"], check=True)
            subprocess.run(["git", "-C", str(repo), "symbolic-ref", "refs/remotes/origin/HEAD", "refs/remotes/origin/fork-default"], check=True)
            self.assertEqual(check_main_sync.resolve_base(repo, None), "refs/remotes/upstream/main")

    def test_remote_head_symref_is_preferred_when_upstream_main_absent(self):
        with tempfile.TemporaryDirectory() as directory:
            repo = Path(directory) / "repo"
            repo.mkdir()
            Repo(repo)
            subprocess.run(["git", "-C", str(repo), "branch", "-m", "trunk"], check=True)
            subprocess.run(["git", "-C", str(repo), "update-ref", "refs/remotes/origin/trunk", "HEAD"], check=True)
            subprocess.run(["git", "-C", str(repo), "update-ref", "refs/remotes/origin/main", "HEAD"], check=True)
            subprocess.run(["git", "-C", str(repo), "symbolic-ref", "refs/remotes/origin/HEAD", "refs/remotes/origin/trunk"], check=True)
            self.assertEqual(check_main_sync.resolve_base(repo, None), "refs/remotes/origin/trunk")

    def test_fetch_without_base_uses_remote_head(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            remote = root / "upstream"
            remote.mkdir()
            upstream_repo = Repo(remote)
            subprocess.run(["git", "-C", str(remote), "branch", "-m", "trunk"], check=True)
            clone = root / "clone"
            subprocess.run(["git", "clone", "-q", str(remote), str(clone)], check=True, capture_output=True)
            (remote / "new.txt").write_text("update\n", encoding="utf-8")
            upstream_repo.commit("upstream update")
            subprocess.run(["git", "-C", str(clone), "remote", "rename", "origin", "upstream"], check=True)
            result = subprocess.run(
                [sys.executable, str(TOOL), "--repo", str(clone), "--fetch", "--strict"],
                capture_output=True, text=True, encoding="utf-8",
            )
            self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
            self.assertIn("0 ahead and 1 behind refs/remotes/upstream/trunk", result.stdout)

    def test_fetch_without_base_prefers_advertised_head_after_default_branch_change(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            remote = root / "upstream"
            remote.mkdir()
            upstream_repo = Repo(remote)
            subprocess.run(["git", "-C", str(remote), "branch", "-m", "trunk"], check=True)
            clone = root / "clone"
            subprocess.run(["git", "clone", "-q", str(remote), str(clone)], check=True, capture_output=True)
            subprocess.run(["git", "-C", str(clone), "remote", "rename", "origin", "upstream"], check=True)
            subprocess.run(["git", "-C", str(remote), "checkout", "-q", "-b", "main"], check=True)
            (remote / "new.txt").write_text("new default\n", encoding="utf-8")
            upstream_repo.commit("upstream main update")
            subprocess.run(["git", "-C", str(remote), "symbolic-ref", "HEAD", "refs/heads/main"], check=True)
            result = subprocess.run(
                [sys.executable, str(TOOL), "--repo", str(clone), "--fetch", "--strict"],
                capture_output=True, text=True, encoding="utf-8",
            )
            self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
            self.assertIn("0 ahead and 1 behind refs/remotes/upstream/main", result.stdout)

    def test_fetch_without_base_compares_against_fetched_fallback_candidate(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            remote = root / "upstream"
            remote.mkdir()
            upstream_repo = Repo(remote)
            subprocess.run(["git", "-C", str(remote), "branch", "-m", "main"], check=True)
            clone = root / "clone"
            subprocess.run(["git", "clone", "-q", str(remote), str(clone)], check=True, capture_output=True)
            subprocess.run(["git", "-C", str(clone), "remote", "rename", "origin", "upstream"], check=True)
            subprocess.run(["git", "-C", str(clone), "update-ref", "refs/remotes/upstream/deleted", "HEAD"], check=True)
            subprocess.run(["git", "-C", str(clone), "symbolic-ref", "refs/remotes/upstream/HEAD", "refs/remotes/upstream/deleted"], check=True)
            (remote / "upstream.txt").write_text("upstream advance\n", encoding="utf-8")
            upstream_repo.commit("upstream advance")
            subprocess.run(["git", "-C", str(remote), "checkout", "--detach", "-q", "HEAD"], check=True)
            result = subprocess.run(
                [sys.executable, str(TOOL), "--repo", str(clone), "--fetch", "--strict"],
                capture_output=True, text=True, encoding="utf-8",
            )
            self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
            self.assertIn("0 ahead and 1 behind refs/remotes/upstream/main", result.stdout)

    def test_fetch_does_not_fall_back_from_failing_upstream_to_origin(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            origin_remote = root / "origin"
            origin_remote.mkdir()
            origin_repo = Repo(origin_remote)
            subprocess.run(["git", "-C", str(origin_remote), "branch", "-m", "main"], check=True)
            clone = root / "clone"
            subprocess.run(["git", "clone", "-q", str(origin_remote), str(clone)], check=True, capture_output=True)
            subprocess.run(["git", "-C", str(clone), "remote", "add", "upstream", str(root / "missing-upstream")], check=True)
            (origin_remote / "origin.txt").write_text("origin advance\n", encoding="utf-8")
            origin_repo.commit("origin advance")
            result = subprocess.run(
                [sys.executable, str(TOOL), "--repo", str(clone), "--fetch", "--strict"],
                capture_output=True, text=True, encoding="utf-8",
                env={**os.environ, "PYTHONIOENCODING": "utf-8"},
            )
            self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
            self.assertIn("git fetch --quiet failed", result.stderr)
            self.assertIn(str(clone), result.stderr)

    def test_fetch_with_upstream_does_not_query_origin(self):
        ls_remote_remotes = []
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            upstream_remote = root / "upstream"
            upstream_remote.mkdir()
            upstream_repo = Repo(upstream_remote)
            subprocess.run(["git", "-C", str(upstream_remote), "branch", "-m", "main"], check=True)
            clone = root / "clone"
            subprocess.run(["git", "clone", "-q", str(upstream_remote), str(clone)], check=True, capture_output=True)
            subprocess.run(["git", "-C", str(clone), "remote", "rename", "origin", "upstream"], check=True)
            subprocess.run(["git", "-C", str(clone), "remote", "add", "origin", str(root / "unreachable-origin")], check=True)
            (upstream_remote / "up.txt").write_text("upstream advance\n", encoding="utf-8")
            upstream_repo.commit("upstream advance")

            real_git = check_main_sync.git

            def tracking_git(repo, *args, check=True):
                if args and args[0] == "ls-remote":
                    ls_remote_remotes.append(args[-2])
                return real_git(repo, *args, check=check)

            with unittest.mock.patch.object(check_main_sync, "git", side_effect=tracking_git):
                output = io.StringIO()
                with contextlib.redirect_stdout(output):
                    code = check_main_sync.main(["--repo", str(clone), "--fetch", "--strict"])
            self.assertEqual(code, 1)
            self.assertEqual(ls_remote_remotes, ["upstream"])


class GitVersionTests(unittest.TestCase):
    @staticmethod
    def version(text):
        return unittest.mock.patch.object(check_main_sync, "git", lambda *args, **kwargs: types.SimpleNamespace(stdout=text))

    def test_parses_major_and_minor(self):
        with self.version("git version 2.43.0.windows.1\n"):
            self.assertEqual(check_main_sync.git_version(Path(".")), (2, 43))
        with self.version("git version 2.5"):
            self.assertEqual(check_main_sync.git_version(Path(".")), (2, 5))

    def test_unrecognised_output_has_no_version(self):
        for text in ("", "not git\n", "git version unknown"):
            with self.subTest(text=text), self.version(text):
                self.assertIsNone(check_main_sync.git_version(Path(".")))


class WriteStdoutTests(unittest.TestCase):
    def test_write_stdout_ignores_absent_stdout(self):
        original = check_main_sync.sys.stdout
        try:
            check_main_sync.sys.stdout = None
            check_main_sync.write_stdout("output")
        finally:
            check_main_sync.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = check_main_sync.sys.stdout
        try:
            broken = BrokenPipe()
            check_main_sync.sys.stdout = broken
            with unittest.mock.patch.object(check_main_sync.os, "open", side_effect=OSError(24, "too many open files")):
                check_main_sync.write_stdout("output")
            self.assertIsNot(check_main_sync.sys.stdout, broken)
            check_main_sync.sys.stdout.flush()
        finally:
            check_main_sync.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = check_main_sync.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            check_main_sync.sys.stdout = broken
            with unittest.mock.patch.object(check_main_sync.os, "open", return_value=devnull), \
                    unittest.mock.patch.object(check_main_sync.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                check_main_sync.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(check_main_sync.sys.stdout, broken)
            check_main_sync.sys.stdout.flush()
        finally:
            check_main_sync.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
