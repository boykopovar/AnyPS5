import copy
import io
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pr_overlap

EXPORT = "int APS5_VABI shared_nid_postfix(int value) { return value; }\n"


def run(*args):
    return subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@t", "-c", "maintenance.auto=false", *args],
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


class BranchBatchFixture(BranchScanFixture):
    def batch(self, *names, extra=()):
        output = io.StringIO()
        prs = {n: dict(pr) for n, pr in self.prs.items() if n}
        args = ["--repo", "owner/project", "--head-repo", "mine/project", "--json", *extra]
        with patch.object(pr_overlap, "open_prs", return_value=prs) as inventory, \
                patch.object(pr_overlap, "base_commit", return_value=run("rev-parse", "refs/pr/base")), \
                patch.object(pr_overlap, "BASE_REF"), patch.object(pr_overlap, "progress"), \
                patch.object(pr_overlap, "fetch_heads", wraps=pr_overlap.fetch_heads) as fetch, \
                patch.object(sys, "stdout", output):
            result = pr_overlap.main(args + [part for name in names for part in ("--branch", name)])
        inventory.assert_called_once()
        fetch.assert_called_once()
        return result, json.loads(output.getvalue())


class LiteralPathTests(unittest.TestCase):
    def test_range_queries_use_literal_pathspecs(self):
        path = "core/libs/prx/libExample/a*.cpp"
        with patch.object(pr_overlap, "BASE_REF", "base"), patch.object(
                pr_overlap, "git", return_value="@@ -2 +2 @@") as git:
            pr_overlap.hunks({"tree": "head"}, path)
        self.assertEqual(git.call_args.args[-1], f":(literal){path}")
        with patch.object(pr_overlap, "merge_base", return_value="base"), patch.object(
                pr_overlap, "git", return_value="") as git:
            pr_overlap.body_exports(
                {"ref": "head"}, {path}, {"core/libs/prx/libExample": {"sceExample": {"sceExample"}}})
        self.assertEqual(git.call_args.args[-1], f":(literal){path}")

    @unittest.skipIf(os.name == "nt", "Windows filenames cannot contain an asterisk")
    def test_glob_filename_does_not_inherit_ranges_from_matching_files(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)

            def git(*args):
                return subprocess.run(["git", *args], cwd=root, check=True, capture_output=True, text=True).stdout

            git("init", "-q")
            git("config", "user.name", "test")
            git("config", "user.email", "test@example.invalid")
            source = root / "core/libs/prx/libExample/a*.cpp"
            other = root / "core/libs/prx/libExample/abc.cpp"
            ordinary = root / "core/libs/prx/libExample/normal.cpp"
            source.parent.mkdir(parents=True)
            try:
                source.write_text("int first = 0;\nint changed = 0;\n" + "\n" * 6 +
                                  "int sceExample() {\n  return 0;\n}\n", encoding="utf-8")
            except OSError as error:
                self.skipTest(f"filesystem does not allow an asterisk in a filename: {error}")
            other.write_text("\n" * 9 + "int other = 0;\n", encoding="utf-8")
            ordinary.write_text("int ordinary = 0;\n", encoding="utf-8")
            git("add", "-A")
            git("commit", "-qm", "base")
            base = git("rev-parse", "HEAD").strip()
            source.write_text("int first = 0;\nint changed = 1;\n" + "\n" * 6 +
                              "int sceExample() {\n  return 0;\n}\n", encoding="utf-8")
            other.write_text("\n" * 9 + "int other = 1;\n", encoding="utf-8")
            ordinary.write_text("int ordinary = 1;\n", encoding="utf-8")
            git("add", "-A")
            git("commit", "-qm", "changes")
            head = git("rev-parse", "HEAD").strip()
            source_path = source.relative_to(root).as_posix()
            ordinary_path = ordinary.relative_to(root).as_posix()
            with patch.object(pr_overlap, "BASE_REF", base):
                self.assertEqual(pr_overlap.hunks({"tree": head}, source_path), [(2, 2)])
                self.assertEqual(pr_overlap.hunks({"tree": head}, ordinary_path), [(1, 1)])
            with patch.object(pr_overlap, "merge_base", return_value=base):
                self.assertEqual(pr_overlap.body_exports(
                    {"ref": head}, {source_path},
                    {"core/libs/prx/libExample": {"sceExample": {"sceExample"}}}), set())


class BranchScanTests(BranchBatchFixture):
    def test_batch_fails_closed_for_shared_base_conflict(self):
        old = run("rev-parse", "refs/pr/base")
        base = commit_on_base(old, "upstream", {"a.txt": "upstream\n"})
        run("update-ref", "refs/pr/base", base)
        code, snapshot = self.batch(base, self.prs[0]["ref"])
        self.assertEqual(code, 2)
        clean, conflict = snapshot["results"]
        self.assertEqual(clean["status"], "clean")
        self.assertEqual(conflict["status"], "unverified")
        self.assertEqual(conflict["unverified"], {"1": ["a.txt"]})
        self.assertEqual(conflict["overlaps"], [3])

    def test_fallback_rejects_moving_head_or_base(self):
        pr = {"_number": 7, "sha": "head"}
        metadata = {"head": {"sha": "head"}, "base": {"sha": "base"}, "changed_files": 0}
        for key in ("head", "base"):
            changed = {**metadata, key: {"sha": "moved"}}
            with patch.object(pr_overlap, "BASE_REF", "base"), patch.object(pr_overlap, "REPO", "a/b", create=True), \
                    patch.object(pr_overlap, "gh", side_effect=[json.dumps(metadata), "[]", json.dumps(changed)]), \
                    self.assertRaisesRegex(ValueError, "changed during"):
                pr_overlap.pull_file_data(pr)
        with patch.object(pr_overlap, "BASE_REF", "main-tip"), patch.object(pr_overlap, "REPO", "a/b", create=True), \
                patch.object(pr_overlap, "gh", side_effect=[json.dumps(metadata), "[]", json.dumps(metadata)]):
            pr_overlap.pull_file_data(pr)

    def test_shared_cache_writers_and_failed_replace(self):
        path = Path(".git/pr_overlap-bases.json")
        records = [{str(i): "a" * 40} for i in range(12)]
        with ThreadPoolExecutor(max_workers=4) as pool:
            list(pool.map(lambda data: pr_overlap.save_export_cache(path, "v1", data), records))
        saved = pr_overlap.load_export_cache(path, "v1")
        self.assertIn(saved, records)
        with patch.object(os, "replace", side_effect=PermissionError):
            pr_overlap.save_export_cache(path, "v1", {})
        self.assertEqual(pr_overlap.load_export_cache(path, "v1"), saved)
        self.assertFalse(list(path.parent.glob("pr_overlap-bases.json.*.tmp")))

    def test_branch_movement_and_api_failure_do_not_print_clean_results(self):
        args = ["--repo", "owner/project", "--branch", "tip", "--json"]
        for error in (True, False):
            output = io.StringIO()
            with patch.object(pr_overlap, "open_prs", return_value={}, side_effect=ValueError("api") if error else None), \
                    patch.object(pr_overlap, "base_commit", return_value="base"), \
                    patch.object(pr_overlap, "BASE_REF"), patch.object(pr_overlap, "fetch_heads"), \
                    patch.object(pr_overlap, "push_head", return_value=("tip", None)), \
                    patch.object(pr_overlap, "resolve_branch", side_effect=["before", "after"]), \
                    patch.object(pr_overlap, "own", return_value={}), patch.object(pr_overlap, "scan_all"), \
                    patch.object(pr_overlap, "base_exports", return_value={}), patch.object(sys, "stdout", output), \
                    self.assertRaises(SystemExit):
                pr_overlap.main(args)
            self.assertEqual(json.loads(output.getvalue()), {"status": "failed"})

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


class BranchProbeTests(BranchBatchFixture):
    def test_shared_probes_keep_fork_and_branch_identity(self):
        head = self.prs[0]["ref"]
        names = ["topic/+é", "second", self.prs[2]["sha"]]
        for name in names[:2]:
            run("branch", name, head)
        self.prs[1].update(branch=names[0], head_repo="Mine/project")
        self.prs[3].update(branch=names[0], head_repo="other/project")
        self.prs[4].update(branch=names[1], head_repo="mine/project")
        with patch.object(pr_overlap, "probe", wraps=pr_overlap.probe) as probe:
            code, snapshot = self.batch(*names)
        self.assertEqual(code, 0)
        self.assertEqual(probe.call_count, 4)
        results = snapshot["results"]
        self.assertEqual([row["overlaps"] for row in results], [[3], [1, 3], []])
        self.assertEqual([row["branch"] for row in results], names)
        for name, row in zip(names, results):
            self.assertEqual(row, self.batch(name, extra=["--no-cache"])[1]["results"][0])

    def test_worktrees_share_only_immutable_bases(self):
        head = self.prs[0]["ref"]
        expected = self.batch(head)
        root = Path.cwd()
        linked = root.parent / "linked"
        run("worktree", "add", "--quiet", "--detach", str(linked), head)
        os.chdir(linked)
        try:
            with patch.object(pr_overlap, "merge_base", wraps=pr_overlap.merge_base) as merge_base:
                self.assertEqual(self.batch(head), expected)
                merge_base.assert_not_called()
            with patch.dict(os.environ, {"GIT_REPLACE_REF_BASE": "refs/custom/"}), \
                    patch.object(pr_overlap, "merge_base", wraps=pr_overlap.merge_base) as merge_base:
                self.assertEqual(self.batch(head), expected)
                self.assertEqual(merge_base.call_count, 4)
        finally:
            os.chdir(root)


class BranchCacheTests(BranchBatchFixture):
    def test_snapshot_changes_and_cache_recovery(self):
        head = self.prs[0]["ref"]
        first = self.batch(head)
        path = Path(".git/pr_overlap-bases.json")
        original = path.read_bytes()
        with patch.object(pr_overlap, "merge_base", wraps=pr_overlap.merge_base) as merge_base:
            self.assertEqual(first, self.batch(head))
            merge_base.assert_not_called()
        for broken in (original[:10], original.replace(b"unique-base", b"stale"), original.replace(b"files", b"wrong")):
            path.write_bytes(broken)
            self.assertEqual(first, self.batch(head))
            self.assertEqual(json.loads(path.read_bytes()), json.loads(original))
        path.unlink()
        self.assertEqual(first, self.batch(head, extra=["--no-cache"]))
        self.assertFalse(path.exists())
        self.batch(head)
        self.prs[1]["sha"] = self.prs[4]["sha"]
        self.prs[5] = self.prs.pop(3)
        self.prs[5].update(branch=head, head_repo="mine/project")
        self.assertEqual(self.batch(head)[1]["results"][0]["status"], "clean")
        self.prs[5]["head_repo"] = "other/project"
        self.assertEqual(self.batch(head)[1]["results"][0]["overlaps"], [5])
        run("update-ref", "refs/pr/base", self.prs[2]["sha"])
        self.assertEqual(self.batch(head), self.batch(head, extra=["--no-cache"]))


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
