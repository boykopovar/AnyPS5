import copy
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pr_overlap

EXPORT = "int APS5_VABI shared_nid_postfix(int value) { return value; }\n"


def run(*args):
    return subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@t", *args],
                          capture_output=True, text=True, check=True).stdout.strip()


def write(path, text):
    Path(path).parent.mkdir(parents=True, exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as handle:
        handle.write(text)


def commit_on_base(base, message, files):
    run("checkout", "-q", "--detach", base)
    for path, text in files.items():
        write(path, text)
    run("add", "-A")
    run("commit", "-q", "-m", message)
    return run("rev-parse", "HEAD")


class RepositoryTestCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(directory.cleanup)
        cls.template = Path(directory.name)
        old = os.getcwd()
        os.chdir(cls.template)
        try:
            cls.build()
        finally:
            os.chdir(old)

    def setUp(self):
        self.old = os.getcwd()
        self.tmp = tempfile.TemporaryDirectory()
        root = Path(self.tmp.name) / "repository"
        shutil.copytree(self.template, root, symlinks=True)
        os.chdir(root)
        self.prs = copy.deepcopy(self.template_prs)

    def tearDown(self):
        os.chdir(self.old)
        self.tmp.cleanup()


class BranchScanFixture(RepositoryTestCase):
    @classmethod
    def build(cls):
        run("init", "-q")
        run("config", "core.safecrlf", "false")
        for name in ("a.txt", "b.txt", "c.txt"):
            write(name, "one\ntwo\nthree\n")
        write("core/libs/prx/lib/Existing.cpp", "int Existing() { return 0; }\n")
        run("add", "-A")
        run("commit", "-q", "-m", "base")
        base = run("rev-parse", "HEAD")
        run("update-ref", "refs/pr/base", base)
        branch = commit_on_base(base, "branch", {"a.txt": "branch\ntwo\nthree\n", "core/libs/prx/lib/Branch.cpp": EXPORT})
        numbers = {
            1: commit_on_base(base, "same lines", {"a.txt": "other\ntwo\nthree\n"}),
            2: commit_on_base(base, "unrelated file", {"c.txt": "one\ntwo\nchanged\n"}),
            3: commit_on_base(base, "same export elsewhere", {"core/libs/prx/lib/Other.cpp": EXPORT}),
            4: commit_on_base(base, "unrelated export", {"core/libs/prx/lib/Third.cpp": "int APS5_VABI other_nid_postfix(int value) { return value; }\n"}),
        }
        for number, sha in numbers.items():
            run("update-ref", f"refs/pr/{number}", sha)
        cls.template_prs = {n: {"ref": f"refs/pr/{n}", "sha": sha, "author": f"author{n}", "depends": set()} for n, sha in numbers.items()}
        cls.template_prs[0] = {"ref": branch, "author": None, "depends": set()}


class BranchScanTests(BranchScanFixture):
    def test_reports_match_a_scan_of_every_pull_request(self):
        everything = copy.deepcopy(self.prs)
        for pr in everything.values():
            pr_overlap.scan(pr)
        pr_overlap.scan_all(self.prs, 2)

        found = {n: pr_overlap.overlaps(self.prs, 0, n) for n in (1, 2, 3, 4)}
        for number, overlap in found.items():
            with self.subTest(number=number):
                self.assertEqual(overlap, pr_overlap.overlaps(everything, 0, number))
        self.assertIn("a.txt", found[1]["conflicts"])
        self.assertEqual(found[3]["exports"], {"shared"})
        self.assertIsNone(found[2])
        self.assertIsNone(found[4])


class BranchSelectionTests(BranchScanFixture):
    def test_only_pull_requests_sharing_a_file_or_an_export_are_merged(self):
        merged = []

        def record(*args, **kwargs):
            merged.append(args[1])
            return real(*args, **kwargs)

        real = pr_overlap.merge
        with patch.object(pr_overlap, "merge", side_effect=record):
            pr_overlap.scan_all(self.prs, 2)

        self.assertCountEqual(merged, [self.prs[0]["ref"], "refs/pr/1", "refs/pr/3"])

    def test_scanning_without_a_branch_still_merges_every_pull_request(self):
        merged = []

        def record(*args, **kwargs):
            merged.append(args[1])
            return real(*args, **kwargs)

        real = pr_overlap.merge
        del self.prs[0]
        with patch.object(pr_overlap, "merge", side_effect=record):
            pr_overlap.scan_all(self.prs, 2)

        self.assertCountEqual(merged, ["refs/pr/1", "refs/pr/2", "refs/pr/3", "refs/pr/4"])


class BranchPathTests(BranchScanFixture):
    def test_a_pull_request_on_a_path_the_base_renamed_is_still_compared(self):
        old = run("rev-parse", "refs/pr/base")
        older = commit_on_base(old, "older pull request", {"b.txt": "older\ntwo\nthree\n"})
        run("checkout", "-q", "--detach", old)
        run("mv", "b.txt", "renamed.txt")
        run("commit", "-q", "-m", "rename on main")
        base = run("rev-parse", "HEAD")
        run("update-ref", "refs/pr/base", base)
        branch = commit_on_base(base, "branch", {"renamed.txt": "branch\ntwo\nthree\n"})
        run("update-ref", "refs/pr/5", older)
        prs = {5: {"ref": "refs/pr/5", "sha": older, "author": "author5", "depends": set()},
               0: {"ref": branch, "author": None, "depends": set()}}
        everything = copy.deepcopy(prs)
        for pr in everything.values():
            pr_overlap.scan(pr)
        pr_overlap.scan_all(prs, 2)
        expected = pr_overlap.overlaps(everything, 0, 5)
        self.assertIsNotNone(expected)
        self.assertIn("renamed.txt", expected["conflicts"])
        self.assertEqual(pr_overlap.overlaps(prs, 0, 5), expected)

    def test_a_pull_request_on_a_path_the_base_deleted_is_merged(self):
        old = run("rev-parse", "refs/pr/base")
        older = commit_on_base(old, "older pull request", {"c.txt": "one\ntwo\nolder\n"})
        run("checkout", "-q", "--detach", old)
        run("rm", "-q", "c.txt")
        run("commit", "-q", "-m", "delete on main")
        base = run("rev-parse", "HEAD")
        run("update-ref", "refs/pr/base", base)
        run("update-ref", "refs/pr/6", older)
        prs = {6: {"ref": "refs/pr/6", "sha": older, "author": "author6", "depends": set()},
               0: {"ref": commit_on_base(base, "branch", {"a.txt": "branch\ntwo\nthree\n"}), "author": None, "depends": set()}}
        merged = []
        real = pr_overlap.merge

        def record(*args, **kwargs):
            merged.append(args[1])
            return real(*args, **kwargs)

        with patch.object(pr_overlap, "merge", side_effect=record):
            pr_overlap.scan_all(prs, 2)
        self.assertIn("refs/pr/6", merged)


class BranchAliasTests(BranchScanFixture):
    def test_a_pull_request_exporting_the_same_nid_under_another_name_is_merged(self):
        base = run("rev-parse", "refs/pr/base")
        nid = pr_overlap.nid_names.compute_nid("shared")
        alias = commit_on_base(base, "same nid by alias", {
            "core/libs/prx/lib/Alias.cpp": f'int APS5_VABI renamed(int value) {{ return value; }}\nAPS5_EXPORT("{nid}", renamed);\n'
        })
        run("update-ref", "refs/pr/5", alias)
        self.prs[5] = {"ref": "refs/pr/5", "sha": alias, "author": "author5", "depends": set()}
        merged = []
        real = pr_overlap.merge

        def record(*args, **kwargs):
            merged.append(args[1])
            return real(*args, **kwargs)

        with patch.object(pr_overlap, "merge", side_effect=record):
            pr_overlap.scan_all(self.prs, 2)

        self.assertIn("refs/pr/5", merged)
        self.assertEqual(pr_overlap.overlaps(self.prs, 0, 5)["exports"], {"shared", "renamed"})


class ExportSourceFixture(RepositoryTestCase):
    template_prs = {}

    @classmethod
    def build(cls):
        run("init", "-q")
        run("config", "core.safecrlf", "false")
        write("core/libs/prx/lib/Existing.cpp", "int Existing() { return 0; }\n")
        run("add", "-A")
        run("commit", "-q", "-m", "base")
        run("update-ref", "refs/pr/base", run("rev-parse", "HEAD"))


class ExportSourceTests(ExportSourceFixture):
    def test_callbacks_in_test_directories_are_not_export_candidates(self):
        base = run("rev-parse", "refs/pr/base")
        for folder in ("test", "tests", "Tests"):
            with self.subTest(folder=folder):
                first_path = f"core/libs/prx/lib/{folder}/First.cpp"
                second_path = f"core/libs/prx/lib/{folder}/nested/Second.cpp"
                first = commit_on_base(base, "first test callback", {first_path: EXPORT})
                second = commit_on_base(base, "second test callback", {second_path: EXPORT})
                prs = {0: {"ref": first, "author": None, "depends": set()},
                       1: {"ref": second, "author": "other", "depends": set()}}
                for number, path in ((0, first_path), (1, second_path)):
                    files, found, existing = pr_overlap.probe(prs[number])
                    self.assertEqual(files, {path})
                    self.assertEqual(found, (set(), {}))
                    self.assertEqual(existing, set())
                    pr_overlap.scan(prs[number])
                    self.assertEqual(prs[number]["exports"], set())
                    self.assertEqual(prs[number]["added_exports"], {})
                    self.assertEqual(prs[number]["removed_exports"], {})
                self.assertIsNone(pr_overlap.overlaps(prs, 0, 1))

    def test_production_exports_in_test_named_files_still_overlap(self):
        base = run("rev-parse", "refs/pr/base")
        first = commit_on_base(base, "production test named file", {"core/libs/prx/lib/src/TestExports.cpp": EXPORT})
        second = commit_on_base(base, "other production definition", {"core/libs/prx/lib/testing/Other.cpp": EXPORT})
        prs = {0: {"ref": first, "author": None, "depends": set()},
               1: {"ref": second, "author": "other", "depends": set()}}
        for pr in prs.values():
            self.assertEqual(pr_overlap.probe(pr)[1][0], {"shared"})
            pr_overlap.scan(pr)
        self.assertEqual(pr_overlap.overlaps(prs, 0, 1)["exports"], {"shared"})


class ExportChangeTests(ExportSourceFixture):
    def test_conflicting_test_sources_are_still_reported(self):
        path = "core/libs/prx/lib/tests/Shared.cpp"
        base = commit_on_base(run("rev-parse", "refs/pr/base"), "test source base", {path: "int value = 0;\n"})
        run("update-ref", "refs/pr/base", base)
        first = commit_on_base(base, "first test edit", {path: "int value = 1;\n" + EXPORT})
        second = commit_on_base(base, "other test edit", {path: "int value = 2;\n" + EXPORT})
        prs = {0: {"ref": first, "author": None, "depends": set()},
               1: {"ref": second, "author": "other", "depends": set()}}
        for pr in prs.values():
            pr_overlap.scan(pr)
        overlap = pr_overlap.overlaps(prs, 0, 1)
        self.assertIn(path, overlap["conflicts"])
        self.assertEqual(overlap["exports"], set())

    def test_moving_test_callback_to_production_reports_a_new_export(self):
        test_path = "core/libs/prx/lib/tests/Old.cpp"
        base = commit_on_base(run("rev-parse", "refs/pr/base"), "existing production and test callback", {
            test_path: EXPORT, "core/libs/prx/lib/src/Original.cpp": EXPORT,
        })
        run("update-ref", "refs/pr/base", base)
        run("rm", test_path)
        write("core/libs/prx/lib/src/Additional.cpp", EXPORT)
        run("add", "-A")
        run("commit", "-q", "-m", "remove test callback and add production definition")
        pr = {"ref": run("rev-parse", "HEAD")}
        pr_overlap.scan(pr)
        self.assertEqual(pr["removed_exports"], {})
        findings = pr_overlap.main_export_findings({1: pr}, pr_overlap.base_exports("refs/pr/base"))
        self.assertIn("shared", findings.get(1, {}))


if __name__ == "__main__":
    unittest.main()
