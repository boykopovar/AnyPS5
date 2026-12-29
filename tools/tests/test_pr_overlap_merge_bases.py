import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pr_overlap

MAIN_FILES = [f"main{index}.txt" for index in range(5)]


def run(*args, date="2026-01-01T00:00:00"):
    env = {**os.environ, "GIT_AUTHOR_DATE": date, "GIT_COMMITTER_DATE": date}
    return subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@t", "-c", "maintenance.auto=false", *args],
                          capture_output=True, text=True, check=True, env=env).stdout.strip()


def write(path, text):
    Path(path).parent.mkdir(parents=True, exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as handle:
        handle.write(text)


def commit(parent, message, files, date="2026-01-01T00:00:00"):
    run("checkout", "-q", "--detach", parent)
    for path, text in files.items():
        write(path, text)
    run("add", "-A")
    run("commit", "-q", "-m", message, date=date)
    return run("rev-parse", "HEAD")


def merge(ours, theirs, message):
    run("checkout", "-q", "--detach", ours)
    run("merge", "-q", "--no-ff", "--no-edit", "-m", message, theirs, date="2026-01-04T00:00:00")
    return run("rev-parse", "HEAD")


class HistoryTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(directory.cleanup)
        cls.template = Path(directory.name)
        previous = os.getcwd()
        try:
            os.chdir(cls.template)
            cls.create_history()
        finally:
            os.chdir(previous)

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        root = Path(directory.name) / "repo"
        shutil.copytree(self.template, root, symlinks=True)
        self.addCleanup(os.chdir, os.getcwd())
        os.chdir(root)


class MergeBaseTests(HistoryTests):
    @classmethod
    def create_history(cls):
        run("init", "-q")
        write("shared.txt", "one\ntwo\nthree\n")
        for name in MAIN_FILES:
            write(name, "base\n")
        run("add", "-A")
        run("commit", "-q", "-m", "root")
        root = run("rev-parse", "HEAD")
        main_side = commit(root, "main side", {name: "main\n" for name in MAIN_FILES}, "2026-01-02T00:00:00")
        side = commit(root, "stale copy of part of main", {MAIN_FILES[0]: "main\n"}, "2026-01-03T00:00:00")
        main = merge(main_side, side, "main takes the stale copy")
        head = merge(side, main_side, "pull request takes main")
        cls.bases = run("merge-base", "--all", main, head).split()
        cls.side = side
        cls.main = main
        cls.head = head
        run("update-ref", "refs/pr/base", main)

    def pull_request(self, files):
        files = {**files, "core/libs/prx/lib/Pull.cpp": "int APS5_VABI pulled_nid_postfix(int value) { return value; }\n"}
        sha = commit(self.head, "pull request change", files)
        run("update-ref", "refs/pr/1", sha)
        return {"ref": "refs/pr/1", "sha": sha, "author": "author", "depends": set()}

    def test_history_has_two_merge_bases_and_git_picks_the_stale_one(self):
        self.assertEqual(len(self.bases), 2)
        self.assertEqual(run("merge-base", self.main, self.head), self.side)

    def test_conflicting_pull_request_lists_only_its_own_files(self):
        run("update-ref", "refs/pr/base", commit(self.main, "main edits shared", {"shared.txt": "main\ntwo\nthree\n"}))
        pr = self.pull_request({"shared.txt": "pull\ntwo\nthree\n"})

        pr_overlap.scan(pr)

        self.assertIsNone(pr["tree"])
        self.assertEqual(pr["files"], {"shared.txt", "core/libs/prx/lib/Pull.cpp"})
        self.assertEqual(pr["added"], {"core/libs/prx/lib/Pull.cpp"})

    def test_probe_lists_only_the_pull_request_files(self):
        pr = self.pull_request({"shared.txt": "pull\ntwo\nthree\n"})

        files, (exports, _), existing = pr_overlap.probe(pr)

        self.assertEqual(files, {"shared.txt", "core/libs/prx/lib/Pull.cpp"})
        self.assertEqual(existing, {"shared.txt"})
        self.assertEqual(exports, {"pulled"})

    def test_single_merge_base_is_unchanged(self):
        sha = commit(self.main, "plain pull request", {"shared.txt": "plain\ntwo\nthree\n"})
        run("update-ref", "refs/pr/2", sha)

        files, _, _ = pr_overlap.probe({"ref": "refs/pr/2"})

        self.assertEqual(files, {"shared.txt"})


class PrerequisiteHistoryTests(HistoryTests):
    @classmethod
    def create_history(cls):
        run("init", "-q")
        run("config", "commit.gpgsign", "false")
        write("config.txt", "fence=old\ninline=old\nend\n")
        write("main.txt", "base\n")
        run("add", "-A")
        run("commit", "-q", "-m", "base")
        cls.root = run("rev-parse", "HEAD")
        cls.parent = commit(cls.root, "shared prerequisite", {"config.txt": "fence=old\nescape=shared\ninline=new\nend\n"})
        cls.main = commit(cls.root, "main advances independently", {"main.txt": "main\n"})
        run("update-ref", "refs/pr/base", cls.main)

    def pull_requests(self, conflict=False):
        left = commit(self.parent, "left follow-up", {"config.txt": "fence=left\nfence=expanded\nescape=shared\ninline=new\nend\n"})
        changes = {"config.txt": "fence=right\nescape=shared\ninline=new\nend\n"} if conflict else {"right.txt": "right\n"}
        right = commit(self.parent, "right follow-up", changes)
        prs = {1: {"ref": left, "author": "left", "depends": {3}},
               2: {"ref": right, "author": "right", "depends": {3}},
               3: {"ref": self.parent, "author": "parent", "depends": set()}}
        for pr in prs.values():
            pr_overlap.scan(pr)
            self.assertIsNotNone(pr["tree"])
        return prs

    def test_compatible_followups_keep_the_shared_prerequisite(self):
        prs = self.pull_requests()
        raw = subprocess.run(["git", "merge-tree", "--write-tree", prs[1]["ref"], prs[2]["ref"]], capture_output=True)
        self.assertEqual(raw.returncode, 0)
        self.assertIsNone(pr_overlap.overlaps(prs, 1, 2))

    def test_comparison_commits_keep_both_actual_common_bases(self):
        prs = self.pull_requests()
        bases = set(run("merge-base", "--all", prs[1]["tree"], prs[2]["tree"]).split())
        self.assertEqual(bases, {self.main, self.parent})
        for number in (1, 2):
            ancestry = subprocess.run(["git", "merge-base", "--is-ancestor", prs[number]["ref"], prs[number]["tree"]])
            self.assertEqual(ancestry.returncode, 0)

    def test_incompatible_followups_still_report_their_conflict(self):
        prs = self.pull_requests(conflict=True)
        found = pr_overlap.overlaps(prs, 1, 2)
        self.assertIsNotNone(found)
        self.assertIn("config.txt", found["conflicts"])

    def test_scanning_the_base_itself_remains_empty(self):
        pr = {"ref": "refs/pr/base"}
        pr_overlap.scan(pr)
        self.assertIsNotNone(pr["tree"])
        self.assertEqual(pr["files"], set())
        self.assertEqual(pr["added_exports"], {})


class BatchDiffTests(HistoryTests):
    EXPORT = "core/libs/prx/libSceFoo/Export.cpp"

    @classmethod
    def create_history(cls):
        run("init", "-q")
        write("shared.txt", "one\n")
        write(cls.EXPORT, "int sceFooA() { return 0; }\n")
        run("add", "-A")
        run("commit", "-q", "-m", "root")
        root = run("rev-parse", "HEAD")
        run("branch", "base", root)
        commit(root, "edit", {"shared.txt": "two\f\n" + "0" * 40 + "\n", "0" * 40: "hex name\n",
                              cls.EXPORT: "int sceFooA() { return 0; }\nint sceFooB() { return 1; }\n"})
        run("branch", "edit")
        run("checkout", "-q", "--detach", root)
        Path(cls.EXPORT).unlink()
        write("core/libs/prx/libSceBar/Export.cpp", "int sceFooA() { return 0; }\n")
        run("add", "-A")
        run("commit", "-q", "-m", "move")
        run("branch", "move")
        run("branch", "same", root)
        old = ["return 0;", "int sceFooA();", "return 0;", "}", "return 0;", "x++;", "}", "{", "int sceFooB();", "{"]
        new = old[:5] + ["int sceFooB();", "x++;", "x++;", "{", "}", "{", "int sceFooB();", "{"]
        run("branch", "lines-old", commit(root, "lines old", {cls.EXPORT: "\n".join(old) + "\n"}))
        run("branch", "lines-new", commit("lines-old", "lines new", {cls.EXPORT: "\n".join(new) + "\n"}))

    def test_one_batched_call_returns_each_pair_diff(self):
        pairs = [("base", "edit"), ("base", "same"), ("base", "move"), (run("rev-parse", "edit"), "base")]
        cases = [(("--name-status", "--no-renames", "-z"), ("--name-status", "--no-renames", "-z")),
                 (("-p", "--find-renames", "-l1000", "-U0", "--no-color", "--", *pr_overlap.EXPORT_PATHS),
                  ("--find-renames", "-l1000", "-U0", "--no-color"))]
        for batch, single in cases:
            with self.subTest(batch=batch[0]):
                separate = [pr_overlap.git("diff", *single, old, new, *batch[batch.index("--"):] if "--" in batch else ())
                            for old, new in pairs]
                self.assertEqual(pr_overlap.diff_many(pairs, *batch), separate)
                self.assertTrue(all(separate[index] for index in (0, 2, 3)))
                self.assertEqual(separate[1], "")

    def test_batched_patches_follow_the_configured_algorithm_and_textconv(self):
        pairs = [("lines-old", "lines-new")]
        patch = ("--find-renames", "-l1000", "-U0", "--no-color")
        plain = pr_overlap.diff_many(pairs, "-p", *patch, "--", *pr_overlap.EXPORT_PATHS)
        for config, attributes in ((("diff.algorithm", "patience"), ""),
                                   (("diff.upper.textconv", "sed s/int/INT/g"), "*.cpp diff=upper\n")):
            with self.subTest(config=config[0]):
                run("config", *config)
                write(".git/info/attributes", attributes)
                separate = pr_overlap.git("diff", *patch, *pairs[0], "--", *pr_overlap.EXPORT_PATHS)
                self.assertNotEqual(separate, plain[0])
                self.assertEqual(pr_overlap.diff_many(pairs, "-p", *pr_overlap.patch_options(), *patch, "--",
                                                      *pr_overlap.EXPORT_PATHS), [separate])
                run("config", "--unset", config[0])
                write(".git/info/attributes", "")


if __name__ == "__main__":
    unittest.main()
