import io
import os
import shutil
import sys
from datetime import datetime, timezone
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
try:
    import progress_prs
except ModuleNotFoundError:
    progress_prs = None


PROGRESS_PRS_TEST_SHARDS = 3


def iter_test_cases(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from iter_test_cases(test)
        else:
            yield test


def discovered_test_cases():
    suite = unittest.defaultTestLoader.loadTestsFromModule(sys.modules[__name__])
    return sorted(iter_test_cases(suite), key=lambda test: test.id())


def progress_prs_test_shard(shard, shard_count=PROGRESS_PRS_TEST_SHARDS):
    if shard_count <= 0 or shard < 0 or shard >= shard_count:
        raise ValueError("shard index must be within the shard count")
    tests = discovered_test_cases()
    return unittest.TestSuite(test for index, test in enumerate(tests) if index % shard_count == shard)


class TestShardTests(unittest.TestCase):
    def test_shards_discover_each_case_once(self):
        discovered = [test.id() for test in discovered_test_cases()]
        sharded = [test.id() for shard in range(PROGRESS_PRS_TEST_SHARDS)
                   for test in iter_test_cases(progress_prs_test_shard(shard))]
        self.assertEqual(sorted(sharded), sorted(discovered))
        self.assertEqual(len(sharded), len(set(sharded)))
        self.assertTrue(all(len(list(iter_test_cases(progress_prs_test_shard(shard)))) > 0
                            for shard in range(PROGRESS_PRS_TEST_SHARDS)))


class OpenPrProgressTests(unittest.TestCase):
    source_path = Path("core/libs/prx/libSceExample/Export.cpp")

    @classmethod
    def setUpClass(cls):
        template = tempfile.TemporaryDirectory()
        cls.addClassCleanup(template.cleanup)
        cls.template = Path(template.name)
        source = cls.template / cls.source_path
        source.parent.mkdir(parents=True)
        cls.write_source(source, {"first": "stub", "second": "stub"})
        for args in (("init", "-b", "main"), ("config", "user.name", "test"),
                     ("config", "user.email", "test@example.invalid"), ("add", "."), ("commit", "-m", "base")):
            subprocess.run(["git", *args], cwd=cls.template, check=True, capture_output=True)
        cls.base = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=cls.template, text=True).strip()

    def setUp(self):
        self.assertIsNotNone(progress_prs, "open-PR progress estimator must be available")
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name) / "repo"
        shutil.copytree(self.template, self.root)
        self.source = self.root / self.source_path

    def git(self, *args, check=True):
        result = subprocess.run(["git", *args], cwd=self.root, capture_output=True, text=True)
        if check and result.returncode:
            self.fail(result.stderr)
        return result

    @staticmethod
    def write_source(source, implementations):
        lines = []
        for name, implementation in implementations.items():
            body = "NotImplemented_nid_no_patch(__func__); return 0;" if implementation == "stub" else f"return {implementation};"
            lines.append(f"int APS5_VABI {name}() {{ {body} }}")
            lines.append("")
        source.write_text("\n".join(lines) + "\n", encoding="utf-8")

    def branch(self, number, changes, parent=None):
        self.git("checkout", "--detach", parent or self.base)
        lines = self.source.read_text(encoding="utf-8").splitlines()
        for index, line in enumerate(lines):
            for name, value in changes.items():
                if f" {name}()" in line:
                    body = "NotImplemented_nid_no_patch(__func__); return 0;" if value == "stub" else f"return {value};"
                    lines[index] = f"int APS5_VABI {name}() {{ {body} }}"
        self.source.write_text("\n".join(lines) + "\n", encoding="utf-8")
        self.git("add", ".")
        self.git("commit", "-m", f"PR {number}")
        head = self.git("rev-parse", "HEAD").stdout.strip()
        ref = f"refs/open-pr-progress/{number}"
        self.git("update-ref", ref, head)
        return {"sha": head, "ref": ref, "depends": set()}

    def test_open_prs_for_distinct_functions_are_combined(self):
        first = self.branch(1, {"first": "1"})
        second = self.branch(2, {"second": "2"})
        baseline = progress_prs.measure(self.root, self.base)
        combined, included, excluded = progress_prs.integrate_pull_requests(
            self.root, {1: first, 2: second}, self.base, "boykopovar/AnyPS5")
        potential = progress_prs.measure(self.root, combined)
        self.assertEqual(included, {1, 2})
        self.assertEqual(excluded, {})
        self.assertEqual((baseline["done"], baseline["total"]), (0, 2))
        self.assertEqual((potential["done"], potential["total"]), (2, 2))

    def test_no_open_prs_matches_current_progress(self):
        baseline = progress_prs.measure(self.root, self.base)
        combined, included, excluded = progress_prs.integrate_pull_requests(
            self.root, {}, self.base, "boykopovar/AnyPS5")
        self.assertEqual(combined, self.base)
        self.assertEqual(included, set())
        self.assertEqual(excluded, {})
        self.assertEqual(progress_prs.measure(self.root, combined), baseline)

    def test_measure_restores_scan_root_after_success_and_removes_worktree(self):
        sentinel = Path("original-scan-root")
        previous = progress_prs.progress.PRX
        progress_prs.progress.PRX = sentinel
        observed = []
        original_git = progress_prs.git

        def collect():
            observed.append(progress_prs.progress.PRX)
            return {"done": 1, "total": 2, "percent": 50.0}

        try:
            with patch.object(progress_prs.progress, "collect_libraries", side_effect=collect), \
                    patch.object(progress_prs, "git", wraps=original_git) as git_call:
                result = progress_prs.measure(self.root, self.base)
            self.assertEqual(result, {"done": 1, "total": 2, "percent": 50.0})
            self.assertEqual(progress_prs.progress.PRX, sentinel)
            self.assertEqual(len(observed), 1)
            self.assertNotEqual(observed[0], sentinel)
            remove_call = next(call for call in git_call.call_args_list if call.args[1] == "worktree"
                               and call.args[2] == "remove")
            self.assertFalse(Path(remove_call.args[4]).exists())
        finally:
            progress_prs.progress.PRX = previous

    def test_measure_restores_scan_root_after_collector_failure_and_removes_worktree(self):
        sentinel = Path("original-scan-root")
        previous = progress_prs.progress.PRX
        progress_prs.progress.PRX = sentinel
        observed = []
        original_git = progress_prs.git

        def fail_collect():
            observed.append(progress_prs.progress.PRX)
            raise RuntimeError("collector failed")

        try:
            with patch.object(progress_prs.progress, "collect_libraries", side_effect=fail_collect), \
                    patch.object(progress_prs, "git", wraps=original_git) as git_call, \
                    self.assertRaisesRegex(RuntimeError, "collector failed"):
                progress_prs.measure(self.root, self.base)
            self.assertEqual(progress_prs.progress.PRX, sentinel)
            self.assertEqual(len(observed), 1)
            self.assertNotEqual(observed[0], sentinel)
            remove_call = next(call for call in git_call.call_args_list if call.args[1] == "worktree"
                               and call.args[2] == "remove")
            self.assertFalse(Path(remove_call.args[4]).exists())
        finally:
            progress_prs.progress.PRX = previous

    def test_estimate_scans_many_libraries_in_parallel(self):
        for name in ("libSceOther", "libSceThird"):
            path = self.root / "core/libs/prx" / name / "Export.cpp"
            path.parent.mkdir(parents=True)
            path.write_text("int APS5_VABI other() { NotImplemented_nid_no_patch(__func__); return 0; }\n",
                            encoding="utf-8")
        self.git("add", ".")
        self.git("commit", "-m", "more libraries")
        self.base = self.git("rev-parse", "HEAD").stdout.strip()
        first = self.branch(1, {"first": "1"})
        with patch.object(progress_prs, "collect_open_prs", return_value=({1: first}, self.base)), \
                patch("os.cpu_count", return_value=4):
            result = progress_prs.estimate("boykopovar/AnyPS5", self.root)
        self.assertTrue(result["available"], result.get("reason"))
        self.assertEqual((result["baseline"]["done"], result["baseline"]["total"]), (0, 4))
        self.assertEqual((result["potential"]["done"], result["potential"]["total"]), (1, 4))
        self.assertEqual(result["pull_requests"], {"open": 1, "included": 1, "excluded": 0})
        self.assertNotIn("pull_request_details", result)

    def test_estimate_explains_each_pr_and_directly_excluded_dependencies(self):
        first = self.branch(1, {"first": "1"})
        conflict = self.branch(2, {"first": "2"})
        dependent = self.branch(3, {"second": "3"}, parent=conflict["sha"])
        dependent["depends"] = {2}
        independent = self.branch(4, {"second": "4"})
        pulls = {1: first, 2: conflict, 3: dependent, 4: independent}
        with patch.object(progress_prs, "collect_open_prs", return_value=(pulls, self.base)):
            result = progress_prs.estimate("fixture/repo", self.root, explain=True)
        self.assertEqual(result["pull_requests"], {"open": 4, "included": 2, "excluded": 2})
        self.assertEqual(result["excluded_reasons"], {"conflict": 1, "dependency_excluded": 1})
        self.assertEqual(result["pull_request_details"], [
            {"number": 1, "head_sha": first["sha"], "included": True, "reason": None,
             "excluded_dependencies": []},
            {"number": 2, "head_sha": conflict["sha"], "included": False, "reason": "conflict",
             "excluded_dependencies": []},
            {"number": 3, "head_sha": dependent["sha"], "included": False,
             "reason": "dependency_excluded", "excluded_dependencies": [2]},
            {"number": 4, "head_sha": independent["sha"], "included": True, "reason": None,
             "excluded_dependencies": []},
        ])

    def test_identical_implementation_is_only_counted_once(self):
        first = self.branch(1, {"first": "1"})
        second = self.branch(2, {"first": "1"})
        combined, included, excluded = progress_prs.integrate_pull_requests(
            self.root, {1: first, 2: second}, self.base, "boykopovar/AnyPS5")
        self.assertEqual(included, {1, 2})
        self.assertEqual(excluded, {})
        self.assertEqual(progress_prs.measure(self.root, combined)["done"], 1)

    def test_conflict_excludes_dependents_but_keeps_independent_prs(self):
        first = self.branch(1, {"first": "1"})
        second = self.branch(2, {"first": "2"})
        third = self.branch(3, {"second": "3"}, parent=second["sha"])
        third["depends"] = {2}
        fourth = self.branch(4, {"second": "4"})
        combined, included, excluded = progress_prs.integrate_pull_requests(
            self.root, {1: first, 2: second, 3: third, 4: fourth}, self.base, "boykopovar/AnyPS5")
        self.assertEqual(included, {1, 4})
        self.assertEqual(excluded, {2: "conflict", 3: "dependency_excluded"})
        self.assertEqual(progress_prs.measure(self.root, combined)["done"], 2)

    def test_a_pr_already_in_the_base_does_not_block_its_dependents(self):
        first = self.branch(1, {"first": "1"})
        first["depends"] = {99}
        self.git("update-ref", "refs/open-pr-progress/2", self.base)
        second = {"sha": self.base, "ref": "refs/open-pr-progress/2", "depends": {1}}
        third = self.branch(3, {"second": "3"})
        third["depends"] = {2}
        with patch.object(progress_prs, "closed_dependency_status", return_value=None):
            combined, included, excluded = progress_prs.integrate_pull_requests(
                self.root, {1: first, 2: second, 3: third}, self.base, "boykopovar/AnyPS5")
        self.assertEqual(included, {2, 3})
        self.assertEqual(excluded, {1: "unresolved_dependency"})
        self.assertEqual(progress_prs.measure(self.root, combined)["done"], 1)

    def test_integrated_head_does_not_probe_stale_closed_dependencies(self):
        present = self.branch(1, {"first": "1"})
        present["depends"] = {99}
        followup = self.branch(2, {"second": "2"}, parent=present["sha"])
        followup["depends"] = {1}
        with patch.object(progress_prs, "closed_dependency_status", side_effect=RuntimeError("dependency unavailable")) as probe:
            _, included, excluded = progress_prs.integrate_pull_requests(
                self.root, {1: present, 2: followup}, present["sha"], "fixture/repo")
        probe.assert_not_called()
        self.assertEqual(included, {1, 2})
        self.assertEqual(excluded, {})

    def test_unresolved_and_cyclic_dependencies_are_excluded(self):
        first = self.branch(1, {"first": "1"})
        second = self.branch(2, {"second": "2"})
        first["depends"] = {99}
        second["depends"] = {1}
        with patch.object(progress_prs, "closed_dependency_status", return_value=None):
            order, excluded = progress_prs.dependency_order({1: first, 2: second}, self.root, self.base,
                                                           "boykopovar/AnyPS5")
        self.assertEqual(order, [2])
        self.assertEqual(excluded, {1: "unresolved_dependency"})

    def test_dependency_cycle_is_reported(self):
        first = self.branch(1, {"first": "1"})
        second = self.branch(2, {"second": "2"})
        first["depends"] = {2}
        second["depends"] = {1}
        order, excluded = progress_prs.dependency_order({1: first, 2: second}, self.root, self.base,
                                                        "boykopovar/AnyPS5")
        self.assertEqual(order, [])
        self.assertEqual(excluded, {1: "dependency_cycle", 2: "dependency_cycle"})

    def test_dependents_of_a_dependency_cycle_are_not_cycle_members(self):
        first = self.branch(1, {"first": "1"})
        second = self.branch(2, {"second": "2"})
        third = self.branch(3, {"second": "3"})
        first["depends"] = {2}
        second["depends"] = {1}
        third["depends"] = {1}
        combined, included, excluded = progress_prs.integrate_pull_requests(
            self.root, {1: first, 2: second, 3: third}, self.base, "boykopovar/AnyPS5")
        self.assertEqual(combined, self.base)
        self.assertEqual(included, set())
        self.assertEqual(excluded, {1: "dependency_cycle", 2: "dependency_cycle", 3: "dependency_excluded"})

    def test_heads_are_fetched_by_commit_when_their_pull_ref_is_missing(self):
        first = self.branch(1, {"first": "1"})
        second = self.branch(2, {"second": "2"})
        missing = "0123456789abcdef0123456789abcdef01234567"
        remote = Path(self.temp.name) / "fixture" / "repo.git"
        subprocess.run(["git", "clone", "-q", "--mirror", str(self.root), str(remote)], check=True)
        checkout = Path(self.temp.name) / "checkout"
        subprocess.run(["git", "init", "-q", str(checkout)], check=True)
        listed = {1: {"sha": first["sha"], "depends": set()}, 2: {"sha": second["sha"], "depends": set()},
                  3: {"sha": missing, "depends": set()}}
        with patch.object(progress_prs, "REMOTE", self.temp.name), \
                patch.object(progress_prs.pr_overlap, "open_prs", return_value=listed):
            pulls, base = progress_prs.collect_open_prs("fixture/repo", checkout)
        self.assertEqual(base, self.base)
        for number, sha in ((1, first["sha"]), (2, second["sha"])):
            fetched = subprocess.run(["git", "rev-parse", pulls[number]["ref"]], cwd=checkout, capture_output=True,
                                     text=True, check=True).stdout.strip()
            self.assertEqual(fetched, sha)
            self.assertNotIn("unavailable", pulls[number])
        self.assertTrue(pulls[3]["unavailable"])

    def test_a_head_fetch_failure_other_than_a_missing_commit_is_an_error(self):
        listed = {1: {"sha": "head", "depends": set()}}

        def fake_git(root, *args, check=True):
            if args[0] == "fetch" and args[-1].startswith("+head:"):
                return subprocess.CompletedProcess([], 128, "", "fatal: unable to access: Could not resolve host\n")
            return subprocess.CompletedProcess([], 0, "base\n", "")

        with patch.object(progress_prs.pr_overlap, "open_prs", return_value=listed), \
                patch.object(progress_prs, "git", side_effect=fake_git):
            with self.assertRaisesRegex(RuntimeError, "Could not resolve host"):
                progress_prs.collect_open_prs("fixture/repo", self.root)

    def test_an_unavailable_head_excludes_it_and_its_dependents(self):
        first = self.branch(1, {"first": "1"})
        second = {"sha": "0123456789abcdef0123456789abcdef01234567", "ref": "refs/open-pr-progress/2",
                  "depends": set(), "unavailable": True}
        third = self.branch(3, {"second": "3"})
        third["depends"] = {2}
        combined, included, excluded = progress_prs.integrate_pull_requests(
            self.root, {1: first, 2: second, 3: third}, self.base, "boykopovar/AnyPS5")
        self.assertEqual(included, {1})
        self.assertEqual(excluded, {2: "head_unavailable", 3: "dependency_excluded"})
        self.assertEqual(progress_prs.measure(self.root, combined)["done"], 1)

    def test_custom_base_branch_is_forwarded_to_open_prs_and_fetch(self):
        custom_base = self.branch(1, {"first": "1"})["sha"]
        self.git("branch", "AnyKyty", custom_base)
        remote = Path(self.temp.name) / "fixture" / "repo.git"
        subprocess.run(["git", "clone", "-q", "--mirror", str(self.root), str(remote)], check=True)
        checkout = Path(self.temp.name) / "checkout"
        subprocess.run(["git", "init", "-q", str(checkout)], check=True)
        with patch.object(progress_prs, "REMOTE", self.temp.name), \
                patch.object(progress_prs.pr_overlap, "open_prs", return_value={}) as open_prs:
            pulls, base = progress_prs.collect_open_prs("fixture/repo", checkout, base="AnyKyty")
        open_prs.assert_called_once_with("AnyKyty")
        self.assertEqual(pulls, {})
        self.assertEqual(base, custom_base)

    def test_cli_base_argument_defaults_to_main_and_accepts_override(self):
        output = Path(self.temp.name) / "out.json"
        with patch.object(progress_prs, "estimate", return_value={"available": True}) as estimate:
            rc = progress_prs.main(["--repo", "simnJS/AnyPS5", "--base", "AnyKyty", "--root", str(self.root),
                                    "--output", str(output)])
        self.assertEqual(rc, 0)
        estimate.assert_called_once_with("simnJS/AnyPS5", self.root, "AnyKyty")

        with patch.dict(progress_prs.os.environ, {}, clear=True), \
                patch.object(progress_prs, "estimate", return_value={"available": True}) as estimate:
            rc = progress_prs.main(["--root", str(self.root), "--output", str(output)])
        self.assertEqual(rc, 0)
        estimate.assert_called_once_with("boykopovar/AnyPS5", self.root, "main")

    def test_cli_explain_argument_enables_per_pr_details(self):
        output = Path(self.temp.name) / "out.json"
        with patch.object(progress_prs, "estimate", return_value={"available": True}) as estimate:
            rc = progress_prs.main(["--repo", "fixture/repo", "--root", str(self.root), "--output", str(output),
                                    "--explain"])
        self.assertEqual(rc, 0)
        estimate.assert_called_once_with("fixture/repo", self.root, "main", explain=True)

    def test_unavailable_estimate_keeps_failure_reason(self):
        with patch.object(progress_prs, "collect_open_prs", side_effect=RuntimeError("API unavailable")):
            result = progress_prs.estimate("boykopovar/AnyPS5", self.root)
        self.assertFalse(result["available"])
        self.assertEqual(result["reason"], "API unavailable")

    def test_estimate_cleanup_preserves_refs_owned_by_another_run(self):
        other_ref = f"{progress_prs.REFS}/other-run/base"
        self.git("update-ref", other_ref, self.base)
        owned_refs = []

        def collect(repo, root, namespace=progress_prs.REFS):
            ref = f"{namespace}/base"
            self.git("update-ref", ref, self.base)
            owned_refs.append(ref)
            raise RuntimeError("fetch stopped after base")

        with patch.object(progress_prs, "collect_open_prs", side_effect=collect):
            for _ in range(2):
                result = progress_prs.estimate("owner/repo", self.root)
                self.assertEqual(result["reason"], "fetch stopped after base")
        self.assertEqual(self.git("rev-parse", other_ref).stdout.strip(), self.base)
        self.assertNotEqual(*owned_refs)
        self.assertEqual(self.git("for-each-ref", "--format=%(refname)", progress_prs.REFS).stdout.splitlines(), [other_ref])

    def test_unavailable_estimate_survives_missing_checkout_cleanup(self):
        missing = self.root / "missing-checkout"
        self.assertFalse(missing.exists())
        with patch.object(progress_prs, "collect_open_prs", side_effect=OSError("checkout missing")):
            result = progress_prs.estimate("boykopovar/AnyPS5", missing)
        self.assertFalse(result["available"])
        self.assertEqual(result["reason"], "checkout missing")

    def test_unavailable_estimate_survives_ref_cleanup_failure(self):
        calls = []
        def fail_cleanup(root, *args, check=True):
            calls.append(args)
            if args[0] == "for-each-ref":
                return subprocess.CompletedProcess([], 0, "refs/heads/aps5-open-pr/1\n", "")
            raise OSError("checkout disappeared during cleanup")
        with patch.object(progress_prs, "collect_open_prs", side_effect=RuntimeError("API unavailable")), \
                patch.object(progress_prs, "git", side_effect=fail_cleanup):
            result = progress_prs.estimate("boykopovar/AnyPS5", self.root)
        self.assertFalse(result["available"])
        self.assertEqual(result["reason"], "API unavailable")
        self.assertEqual(len(calls), 2)

class DependencyProbeFailureTests(unittest.TestCase):
    def test_shared_closed_dependency_is_checked_once_per_ordering_call(self):
        pulls = {1: {"depends": {99}, "sha": "first"},
                 2: {"depends": {99}, "sha": "second"}}
        ancestry = []

        def is_ancestor(root, ancestor, descendant):
            ancestry.append((ancestor, descendant))
            return ancestor == "merged"

        with patch.object(progress_prs, "closed_dependency_status", return_value="merged") as status, \
                patch.object(progress_prs, "is_ancestor", side_effect=is_ancestor):
            first = progress_prs.dependency_order(pulls, Path("fixture"), "base", "fixture/repo")
            self.assertEqual(first, ([1, 2], {}))
            status.assert_called_once_with("fixture/repo", 99)
            self.assertEqual(ancestry.count(("merged", "base")), 1)

            second = progress_prs.dependency_order(pulls, Path("fixture"), "base", "fixture/repo")
            self.assertEqual(second, ([1, 2], {}))
            self.assertEqual(status.call_count, 2)
            self.assertEqual(ancestry.count(("merged", "base")), 2)

    def test_unresolved_shared_dependency_is_checked_once(self):
        pulls = {1: {"depends": {99}, "sha": "first"},
                 2: {"depends": {99}, "sha": "second"}}
        with patch.object(progress_prs, "closed_dependency_status", return_value=None) as status, \
                patch.object(progress_prs, "is_ancestor", return_value=False):
            order, excluded = progress_prs.dependency_order(pulls, Path("fixture"), "base", "fixture/repo")
        self.assertEqual(order, [])
        self.assertEqual(excluded, {1: "unresolved_dependency", 2: "unresolved_dependency"})
        status.assert_called_once_with("fixture/repo", 99)

    def test_dependency_order(self):
        requirements = {9: set(), 7: {8}, 8: {7}, 6: {7, 8}, 5: set(), 4: {3, 5}, 3: {5},
                        2: {1}, 1: {99}, 10: {10}, 11: {6, 10}}
        pulls = {n: {"depends": set(required), "sha": str(n)} for n, required in requirements.items()}
        with patch.object(progress_prs, "is_ancestor", return_value=False), \
                patch.object(progress_prs, "closed_dependency_status", return_value=None):
            order, excluded = progress_prs.dependency_order(pulls, Path("fixture"), "base", "fixture/repo")
        self.assertEqual(order, [2, 5, 3, 4, 9, 6, 11])
        self.assertEqual(excluded, {1: "unresolved_dependency", 7: "dependency_cycle",
                                    8: "dependency_cycle", 10: "dependency_cycle"})
        self.assertEqual({n: pr["depends"] for n, pr in pulls.items()}, requirements)

    def test_missing_dependency_excludes_only_its_dependency_chain(self):
        pulls = {1: {"depends": {99}, "sha": "first"}, 2: {"depends": {1}, "sha": "second"},
                 3: {"depends": set(), "sha": "third"}}
        missing = subprocess.CompletedProcess([], 1, '{"message":"Not Found"}', "gh: Not Found (HTTP 404)\n")
        merge = subprocess.CompletedProcess([], 0, "tree\0", "")

        def fake_git(root, *args, **kwargs):
            return subprocess.CompletedProcess([], 1, "", "") if args[0] == "merge-base" else merge

        for number, request in pulls.items():
            request["ref"] = f"refs/fixture/{number}"
        with patch.object(progress_prs.subprocess, "run", return_value=missing), \
                patch.object(progress_prs, "git", side_effect=fake_git), \
                patch.object(progress_prs, "make_commit", return_value="combined"):
            result = progress_prs.integrate_pull_requests(Path("fixture"), pulls, "base", "owner/repo")
        self.assertEqual(result, ("combined", {3}, {1: "unresolved_dependency", 2: "dependency_excluded"}))

    def test_fatal_closed_dependency_probe_is_not_an_unresolved_dependency(self):
        pulls = {1: {"depends": {99}, "sha": "head"}}
        with patch.object(progress_prs, "closed_dependency_status", return_value="merged"), \
                patch.object(progress_prs, "git", return_value=subprocess.CompletedProcess([], 128, "", "fatal: fixture read failed")):
            with self.assertRaisesRegex(RuntimeError, "fixture read failed"):
                progress_prs.dependency_order(pulls, Path("fixture"), "base", "fixture/repo")

    def test_fatal_open_head_probe_is_not_a_non_ancestor(self):
        pulls = {1: {"depends": set(), "sha": "head"}}
        with patch.object(progress_prs, "git", return_value=subprocess.CompletedProcess([], 128, "", "fatal: fixture read failed")):
            with self.assertRaisesRegex(RuntimeError, "fixture read failed"):
                progress_prs.dependency_order(pulls, Path("fixture"), "base", "fixture/repo")

    def test_normal_non_ancestor_status_keeps_dependency_exclusion(self):
        pulls = {1: {"depends": {99}, "sha": "head"}}
        with patch.object(progress_prs, "closed_dependency_status", return_value="merged"), \
                patch.object(progress_prs, "git", return_value=subprocess.CompletedProcess([], 1, "", "")):
            self.assertEqual(progress_prs.dependency_order(pulls, Path("fixture"), "base", "fixture/repo"),
                             ([], {1: "unresolved_dependency"}))

    def test_ancestry_read_failure_makes_estimate_unavailable(self):
        pulls = {1: {"depends": {99}, "sha": "head"}}
        def git(root, *args, **kwargs):
            return subprocess.CompletedProcess([], 128 if args[0] == "merge-base" else 0, "",
                                               "fatal: fixture read failed" if args[0] == "merge-base" else "")
        with patch.object(progress_prs, "collect_open_prs", return_value=(pulls, "base")), \
                patch.object(progress_prs, "closed_dependency_status", return_value="merged"), \
                patch.object(progress_prs, "measure", return_value={"done": 0, "total": 1, "percent": 0}) as measure, \
                patch.object(progress_prs, "git", side_effect=git):
            result = progress_prs.estimate("fixture/repo", Path("fixture"))
        self.assertFalse(result["available"])
        self.assertEqual(result["reason"], "fatal: fixture read failed")
        self.assertEqual(measure.call_count, 1)


class DependencyBlockTests(unittest.TestCase):
    def test_dependencies_blocked_when_a_dependency_is_excluded(self):
        self.assertTrue(progress_prs.dependencies_blocked({"depends": {1, 2}}, {2: "dependency_excluded"}))

    def test_dependencies_not_blocked_by_unrelated_or_no_exclusions(self):
        self.assertFalse(progress_prs.dependencies_blocked({"depends": {1}}, {3: "dependency_excluded"}))
        self.assertFalse(progress_prs.dependencies_blocked({"depends": set()}, {3: "dependency_excluded"}))



class ClosedDependencyStatusTests(unittest.TestCase):
    def answer(self, returncode=0, stdout=""):
        return subprocess.CompletedProcess(args=[], returncode=returncode, stdout=stdout, stderr="boom")

    def test_unmerged_dependency_has_no_merge_commit(self):
        with patch.object(progress_prs.subprocess, "run", return_value=self.answer(stdout='{"merged_at": null}')):
            self.assertIsNone(progress_prs.closed_dependency_status("owner/repo", 7))

    def test_merged_dependency_returns_its_merge_commit(self):
        merged = '{"merged_at": "2026-01-01T00:00:00Z", "merge_commit_sha": "abc123"}'
        with patch.object(progress_prs.subprocess, "run", return_value=self.answer(stdout=merged)):
            self.assertEqual(progress_prs.closed_dependency_status("owner/repo", 7), "abc123")

    def test_failed_or_invalid_answers_are_errors(self):
        with patch.object(progress_prs.subprocess, "run", return_value=self.answer(returncode=1)):
            with self.assertRaisesRegex(RuntimeError, "could not inspect"):
                progress_prs.closed_dependency_status("owner/repo", 7)
        with patch.object(progress_prs.subprocess, "run", return_value=self.answer(stdout="not json")):
            with self.assertRaisesRegex(RuntimeError, "invalid data"):
                progress_prs.closed_dependency_status("owner/repo", 7)
        with patch.object(progress_prs.subprocess, "run",
                          return_value=self.answer(stdout='{"merged_at": "2026-01-01T00:00:00Z"}')):
            with self.assertRaisesRegex(RuntimeError, "omitted the merge commit"):
                progress_prs.closed_dependency_status("owner/repo", 7)

    def test_malformed_response_shapes_and_merge_commits_name_dependency(self):
        for response in ("[]", "null", "{}", '{"merged_at": "2026-01-01T00:00:00Z", '
                         '"merge_commit_sha": 123}'):
            with self.subTest(response=response), \
                    patch.object(progress_prs.subprocess, "run", return_value=self.answer(stdout=response)), \
                    self.assertRaisesRegex(RuntimeError, "dependency pull request #7"):
                progress_prs.closed_dependency_status("owner/repo", 7)



class MakeCommitTests(unittest.TestCase):
    def test_make_commit_records_both_parents_and_the_estimate_message(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            env = ["-c", "user.name=t", "-c", "user.email=t@example.invalid"]
            subprocess.run(["git", "-C", str(root), "init", "-q"], check=True)
            subprocess.run(["git", "-C", str(root), *env, "commit", "-q", "--allow-empty", "-m", "base"], check=True)
            base = subprocess.run(["git", "-C", str(root), "rev-parse", "HEAD"], capture_output=True, text=True,
                                  check=True).stdout.strip()
            tree = subprocess.run(["git", "-C", str(root), "show", "-s", "--format=%T", "HEAD"], capture_output=True, text=True,
                                  check=True).stdout.strip()
            subprocess.run(["git", "-C", str(root), *env, "commit", "-q", "--allow-empty", "-m", "head"], check=True)
            head = subprocess.run(["git", "-C", str(root), "rev-parse", "HEAD"], capture_output=True, text=True,
                                  check=True).stdout.strip()
            commit = progress_prs.make_commit(root, tree, base, head)
            body = subprocess.run(["git", "-C", str(root), "cat-file", "-p", commit], capture_output=True, text=True,
                                  check=True).stdout
            parents = [line.split()[1] for line in body.splitlines() if line.startswith("parent ")]
            self.assertEqual(parents, [base, head])
            self.assertIn("open PR progress estimate", body)
class TimestampTests(unittest.TestCase):
    def test_timestamp_formats_utc_time_with_a_z_suffix(self):
        fixed = datetime(2026, 1, 2, 3, 4, 5, tzinfo=timezone.utc)
        with patch.object(progress_prs, "datetime") as clock:
            clock.now.return_value = fixed
            self.assertEqual(progress_prs.timestamp(), "2026-01-02T03:04:05Z")
    def test_timestamp_on_the_live_clock_has_no_offset_suffix(self):
        self.assertRegex(progress_prs.timestamp(), r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z$")


class MainTests(unittest.TestCase):
    def test_output_below_a_file_is_rejected_before_the_estimate(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            parent = root / "not-a-directory"
            parent.write_bytes(b"x")
            output = parent / "progress.json"
            with patch.object(progress_prs, "estimate") as estimate, \
                    patch("sys.stderr", io.StringIO()) as errors, self.assertRaises(SystemExit) as raised:
                progress_prs.main(["--output", str(output)])
            self.assertEqual(raised.exception.code, 2)
            self.assertIn(str(output), errors.getvalue())
            self.assertIn(str(parent), errors.getvalue())
            self.assertNotIn("Traceback", errors.getvalue())
            estimate.assert_not_called()

    def test_output_stat_error_is_a_usage_error(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "progress.json"
            with patch.object(Path, "lstat", side_effect=OSError(36, "File name too long")), \
                    patch.object(progress_prs, "estimate") as estimate, \
                    patch("sys.stderr", io.StringIO()) as errors, self.assertRaises(SystemExit) as raised:
                progress_prs.main(["--output", str(output)])
            self.assertEqual(raised.exception.code, 2)
            self.assertIn(str(output), errors.getvalue())
            self.assertIn("File name too long", errors.getvalue())
            self.assertNotIn("Traceback", errors.getvalue())
            estimate.assert_not_called()

    def test_write_error_is_named_after_the_estimate(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "progress.json"
            with patch.object(progress_prs, "estimate", return_value={"available": True}) as estimate, \
                    patch.object(Path, "write_text", side_effect=OSError(13, "Permission denied")), \
                    patch("sys.stdout", io.StringIO()), patch("sys.stderr", io.StringIO()) as errors, \
                    self.assertRaises(SystemExit) as raised:
                progress_prs.main(["--output", str(output)])
            self.assertEqual(raised.exception.code, 2)
            self.assertIn(str(output), errors.getvalue())
            self.assertIn("Permission denied", errors.getvalue())
            estimate.assert_called_once()

    def test_dangling_output_symlink_is_treated_as_missing(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "progress.json"
            output.write_bytes(b"old")
            original_stat = Path.stat

            def stat(path, *, follow_symlinks=True):
                if path == output and follow_symlinks:
                    raise FileNotFoundError(2, "No such file or directory")
                return original_stat(path, follow_symlinks=follow_symlinks)

            with patch.object(Path, "stat", stat), \
                    patch.object(progress_prs, "estimate", return_value={"available": True}) as estimate, \
                    patch("sys.stdout", io.StringIO()):
                code = progress_prs.main(["--output", str(output)])
            self.assertEqual(code, 0)
            estimate.assert_called_once()

    def test_directory_creation_error_is_named_after_the_estimate(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "nested" / "progress.json"
            with patch.object(Path, "mkdir", side_effect=OSError(13, "Permission denied")), \
                    patch.object(progress_prs, "estimate", return_value={"available": True}) as estimate, \
                    patch("sys.stdout", io.StringIO()), patch("sys.stderr", io.StringIO()) as errors, \
                    self.assertRaises(SystemExit) as raised:
                progress_prs.main(["--output", str(output)])
            self.assertEqual(raised.exception.code, 2)
            self.assertIn(str(output), errors.getvalue())
            self.assertIn("Permission denied", errors.getvalue())
            estimate.assert_called_once()

    def test_a_directory_output_is_rejected_before_the_estimate(self):
        with tempfile.TemporaryDirectory() as directory:
            with patch.object(progress_prs, "estimate") as estimate, \
                    patch("sys.stderr"), self.assertRaises(SystemExit) as raised:
                progress_prs.main(["--output", directory])
            self.assertEqual(raised.exception.code, 2)
            estimate.assert_not_called()


class ClosedPipeTests(unittest.TestCase):
    def run_closed(self, available):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        output = Path(directory.name) / "progress.json"
        read_fd, write_fd = os.pipe()
        os.close(read_fd)
        stream = os.fdopen(write_fd, "w", encoding="utf-8")
        try:
            with patch.object(progress_prs, "estimate", return_value={"available": available}), \
                    patch.object(sys, "stdout", stream):
                return progress_prs.main(["--root", str(Path(directory.name)), "--output", str(output)])
        finally:
            stream.close()

    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        for available, expected in ((True, 0), (False, 1)):
            with self.subTest(available=available):
                self.assertEqual(self.run_closed(available), expected)

    def test_write_stdout_ignores_absent_stdout(self):
        original = progress_prs.sys.stdout
        try:
            progress_prs.sys.stdout = None
            progress_prs.write_stdout("output")
        finally:
            progress_prs.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = progress_prs.sys.stdout
        try:
            broken = BrokenPipe()
            progress_prs.sys.stdout = broken
            with patch.object(progress_prs.os, "open", side_effect=OSError(24, "too many open files")):
                progress_prs.write_stdout("output")
            self.assertIsNot(progress_prs.sys.stdout, broken)
            progress_prs.sys.stdout.flush()
        finally:
            progress_prs.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = progress_prs.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            progress_prs.sys.stdout = broken
            with patch.object(progress_prs.os, "open", return_value=devnull), \
                    patch.object(progress_prs.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                progress_prs.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(progress_prs.sys.stdout, broken)
            progress_prs.sys.stdout.flush()
        finally:
            progress_prs.sys.stdout = original


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--shard":
        if len(sys.argv) != 3 or "/" not in sys.argv[2]:
            print("usage: test_progress_prs.py --shard INDEX/COUNT", file=sys.stderr)
            raise SystemExit(2)
        try:
            shard_index, shard_count = (int(part) for part in sys.argv[2].split("/", 1))
            suite = progress_prs_test_shard(shard_index, shard_count)
        except ValueError as error:
            print(f"invalid shard: {error}", file=sys.stderr)
            raise SystemExit(2)
        result = unittest.TextTestRunner().run(suite)
        raise SystemExit(0 if result.wasSuccessful() else 1)
    unittest.main()
