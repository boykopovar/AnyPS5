
import contextlib
import io
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import check_conventions
from nid_names import compute_nid


REPO_ROOT = Path(__file__).resolve().parents[2]
CHECKER = REPO_ROOT / "tools" / "check_conventions.py"
INVALID_REVISION = "this-branch-does-not-exist"
CONVENTIONS_GIT_TEST_SHARDS = 4


class GitErrorHandlingTests(unittest.TestCase):
    def check_invalid_revision(self, option):
        valid = "--head" if option == "--base" else "--base"
        arguments = [valid, "HEAD", option, INVALID_REVISION]
        result = subprocess.run(
            [
                sys.executable,
                str(CHECKER),
                *arguments,
            ],
            cwd=REPO_ROOT,
            capture_output=True,
            text=True,
        )

        self.assertEqual(result.returncode, 2)
        self.assertIn("Git command failed:", result.stderr)
        self.assertIn(INVALID_REVISION, result.stderr)
        self.assertNotIn("Traceback", result.stderr)

    def test_invalid_base_branch(self):
        self.check_invalid_revision("--base")

    def test_invalid_head_branch(self):
        self.check_invalid_revision("--head")


class GitHistoryTests(unittest.TestCase):
    def git(self, repo, *arguments):
        return subprocess.run(["git", "-C", str(repo), "-c", "user.name=Convention Test", "-c", "user.email=test@example.com",
                               "-c", "commit.gpgsign=false", *arguments], capture_output=True, text=True, check=True).stdout

    def check(self, repo, *arguments):
        environment = {key: value for key, value in os.environ.items() if key != "GITHUB_EVENT_PATH"}
        return subprocess.run([sys.executable, str(CHECKER), *arguments], cwd=repo, capture_output=True, text=True,
                              env=environment)

    def test_the_default_base_is_upstream_main_not_a_stale_origin_main(self):
        with tempfile.TemporaryDirectory() as directory:
            repo = Path(directory)
            self.git(repo, "init", "-q")
            self.git(repo, "commit", "-q", "--allow-empty", "-m", "fix(tools): first")
            self.git(repo, "update-ref", "refs/remotes/origin/main", "HEAD")
            self.git(repo, "commit", "-q", "--allow-empty", "-m", "a subject the rules reject")
            self.git(repo, "update-ref", "refs/remotes/upstream/main", "HEAD")
            result = self.check(repo)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            stale = self.check(repo, "--base", "origin/main")
            self.assertEqual(stale.returncode, 1)
            self.assertIn("Commit subject is not Conventional Commits", stale.stdout + stale.stderr)


    def test_shallow_boundary_merge_is_not_reported_as_a_regular_commit(self):
        with tempfile.TemporaryDirectory() as directory:
            origin = Path(directory) / "origin"
            origin.mkdir()
            self.git(origin, "init", "-q", "-b", "trunk")
            self.git(origin, "commit", "-q", "--allow-empty", "-m", "build: add the base")
            self.git(origin, "switch", "-q", "-c", "nested")
            self.git(origin, "switch", "-q", "-c", "side")
            self.git(origin, "commit", "-q", "--allow-empty", "-m", "fix(tools): add side work")
            self.git(origin, "switch", "-q", "nested")
            self.git(origin, "merge", "-q", "--no-ff", "-m", "Merge side fixture", "side")
            self.git(origin, "switch", "-q", "trunk")
            self.git(origin, "merge", "-q", "--no-ff", "-m", "Merge nested fixture", "nested")
            self.git(origin, "commit", "-q", "--allow-empty", "-m", "a subject the rules reject")

            shallow = Path(directory) / "shallow"
            self.git(Path(directory), "clone", "-q", "--depth", "3", "--branch", "trunk", origin.as_uri(), str(shallow))
            self.assertEqual(self.git(shallow, "rev-parse", "--is-shallow-repository").strip(), "true")
            self.assertIn("Merge side fixture", self.git(shallow, "log", "--no-merges", "--format=%s", "HEAD~2..HEAD"))
            result = self.check(shallow, "--base", "HEAD~2")
            self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
            findings = [line for line in result.stdout.splitlines() if "Commit subject is not Conventional Commits:" in line]
            self.assertEqual(len(findings), 1, result.stdout + result.stderr)
            self.assertIn("a subject the rules reject", findings[0])


class UserDiffConfigurationTests(unittest.TestCase):
    EXPECTED = [
        ("core/A.cpp:1", "comment"),
        ("core/A.cpp:4", "comment"),
        ("core/A.cpp:4", "env-reference"),
        ("core/libs/prx/libSceB/Unknown.cpp:1", "unknown-nid"),
        ("docs/dev/ENVIRONMENT.md", "env-reference"),
        ("external/foo", "system-dependency"),
    ]

    @classmethod
    def setUpClass(cls):
        cls.environment = {key: value for key, value in os.environ.items() if not key.startswith(("GIT_CONFIG", "GITHUB_"))}
        cls.environment.update(GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM="1")
        directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(directory.cleanup)
        repo = cls.repo = Path(directory.name) / "repo"
        repo.mkdir()
        cls.attributes = Path(directory.name) / "attributes"
        cls.attributes.write_text("* diff=first-line-dropped\n", encoding="utf-8")
        cls.git(repo, "init", "-q")
        cls.write(repo, "core/A.cpp", "int a;\nint b;\nint c;\nint d;\n")
        cls.write(repo, "core/Old.cpp", 'auto a = std::getenv("APS5_DOCUMENTED");\nauto b = std::getenv("APS5_UNDOCUMENTED");\n')
        cls.write(repo, "docs/dev/ENVIRONMENT.md", "| `APS5_DOCUMENTED` | presence |\n| `APS5_OTHER` | presence |\n")
        cls.write(repo, "core/libs/prx/libSceA/Helper.cpp", 'extern "C" bool Helper_nid_postfix() {\n    return true;\n}\n')
        cls.git(repo, "add", ".")
        cls.git(repo, "commit", "-qm", "build: add the base")
        cls.git(repo, "tag", "base")
        cls.write(repo, ".gitmodules", '[submodule "3rdparty/foo"]\n\tpath = 3rdparty/foo\n\turl = https://example.com/foo.git\n')
        cls.write(repo, "core/A.cpp", 'int a; // one\nint b;\nint c;\nauto d = std::getenv("APS5_NEW_READ"); // four\n')
        nid = compute_nid("Helper")
        cls.write(repo, "core/libs/prx/libSceB/Unknown.cpp",
                  f'APS5_EXPORT("{nid}", sceBUnknown_{nid});\nint APS5_VABI sceBUnknown_{nid}() {{\n'
                  "    NotImplemented_nid_no_patch(__func__);\n    return 0;\n}\n")
        (repo / "core/Old.cpp").rename(repo / "core/New.cpp")
        cls.write(repo, "docs/dev/ENVIRONMENT.md", "| `APS5_OTHER` | presence |\n")
        cls.git(repo, "add", "-A")
        for gitlink in ("3rdparty/foo", "external/foo"):
            cls.git(repo, "update-index", "--add", "--cacheinfo", f"160000,{'1' * 40},{gitlink}")
        cls.git(repo, "commit", "-qm", "build: add foo")
        cls.default = cls.check(repo)

    @classmethod
    def git(cls, repo, *arguments):
        subprocess.run(["git", "-c", "user.name=Convention Test", "-c", "user.email=test@example.com",
                        "-c", "commit.gpgsign=false", *arguments], cwd=repo, capture_output=True, check=True,
                       env=cls.environment)

    @staticmethod
    def write(repo, path, text):
        target = repo / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(text, encoding="utf-8")

    @classmethod
    def check(cls, directory, settings=()):
        environment = dict(cls.environment, GIT_CONFIG_COUNT=str(len(settings)))
        for index, (key, value) in enumerate(settings):
            environment[f"GIT_CONFIG_KEY_{index}"] = key
            environment[f"GIT_CONFIG_VALUE_{index}"] = value
        previous_cwd = Path.cwd()
        previous_env = os.environ.copy()
        captured = io.StringIO()
        stderr = io.StringIO()
        try:
            os.environ.clear()
            os.environ.update(environment)
            os.chdir(directory)
            with contextlib.redirect_stdout(captured), contextlib.redirect_stderr(stderr):
                check = check_conventions.Check("base", "HEAD")
                check.code()
                check.build()
                check.shaders()
                check.assembly()
                check.repository()
                check.docs()
                check.debt_entries()
                check.debt_fragments()
                check.workflows()
                check.commits()
                check.env_reference()
                code = check_conventions.output(check, "boykopovar/AnyPS5")
        finally:
            os.chdir(previous_cwd)
            os.environ.clear()
            os.environ.update(previous_env)
        return code, captured.getvalue(), stderr.getvalue()

    def assert_findings_unchanged(self, *settings):
        self.assertEqual(self.check(self.repo / "core", settings), self.default)

    def test_fixture_findings(self):
        findings = [match.groups() for match in re.finditer(r"^(\S+): error: \[([a-z-]+)\]", self.default[1], re.M)]
        self.assertEqual(findings, self.EXPECTED, self.default)

    def test_subdirectory(self):
        self.assert_findings_unchanged()

    def test_diff_submodule_log(self):
        self.assert_findings_unchanged(("diff.submodule", "log"))

    def test_diff_submodule_diff(self):
        self.assert_findings_unchanged(("diff.submodule", "diff"))

    def test_diff_ignore_submodules(self):
        self.assert_findings_unchanged(("diff.ignoreSubmodules", "all"))

    def test_diff_noprefix(self):
        self.assert_findings_unchanged(("diff.noprefix", "true"))

    def test_diff_dst_prefix(self):
        self.assert_findings_unchanged(("diff.dstPrefix", "x/"))

    def test_diff_relative(self):
        self.assert_findings_unchanged(("diff.relative", "true"))

    def test_color_ui(self):
        self.assert_findings_unchanged(("color.ui", "always"))

    def test_color_diff(self):
        self.assert_findings_unchanged(("color.diff", "always"))

    def test_color_grep(self):
        self.assert_findings_unchanged(("color.grep", "always"))

    def test_diff_external(self):
        self.assert_findings_unchanged(("diff.external", "echo external"))

    def test_diff_inter_hunk_context(self):
        self.assert_findings_unchanged(("diff.interHunkContext", "3"))

    def test_diff_renames(self):
        self.assert_findings_unchanged(("diff.renames", "false"))

    def test_textconv_attributes(self):
        self.assert_findings_unchanged(("core.attributesFile", str(self.attributes)),
                                       ("diff.first-line-dropped.textconv", "sed 1d"))


class GitIgnoreTests(unittest.TestCase):
    def test_tracked_json_files_are_not_ignored(self):
        tracked = subprocess.run(
            ["git", "-C", str(REPO_ROOT), "ls-files", "*.json"],
            capture_output=True,
            text=True,
            check=True,
        ).stdout.splitlines()
        ignored = subprocess.run(
            ["git", "-C", str(REPO_ROOT), "check-ignore", "--no-index", *tracked],
            capture_output=True,
            text=True,
        ).stdout.splitlines()
        self.assertEqual(ignored, [])



class ToolScriptModeTests(unittest.TestCase):
    def test_top_level_python_shebangs_are_executable(self):
        entries = subprocess.run(
            ["git", "-C", str(REPO_ROOT), "ls-files", "-s", "--", "tools/*.py"],
            capture_output=True, text=True, check=True,
        ).stdout.splitlines()
        for entry in entries:
            metadata, relative = entry.split("\t", 1)
            mode = metadata.split()[0]
            if (REPO_ROOT / relative).read_bytes().startswith(b"#!"):
                self.assertEqual(mode, "100755", relative)


def iter_test_cases(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from iter_test_cases(test)
        else:
            yield test


def discovered_test_cases():
    suite = unittest.defaultTestLoader.loadTestsFromModule(sys.modules[__name__])
    return sorted(iter_test_cases(suite), key=lambda test: test.id())


def conventions_git_test_shard(shard, shard_count=CONVENTIONS_GIT_TEST_SHARDS):
    if shard_count <= 0 or shard < 0 or shard >= shard_count:
        raise ValueError("shard index must be within the shard count")
    tests = discovered_test_cases()
    return unittest.TestSuite(test for index, test in enumerate(tests) if index % shard_count == shard)


class TestShardTests(unittest.TestCase):
    def test_shards_discover_each_case_once(self):
        discovered = [test.id() for test in discovered_test_cases()]
        sharded = [test.id() for shard in range(CONVENTIONS_GIT_TEST_SHARDS)
                   for test in iter_test_cases(conventions_git_test_shard(shard))]
        self.assertEqual(sorted(sharded), sorted(discovered))
        self.assertEqual(len(sharded), len(set(sharded)))
        self.assertTrue(all(len(list(iter_test_cases(conventions_git_test_shard(shard)))) > 0
                            for shard in range(CONVENTIONS_GIT_TEST_SHARDS)))


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--shard":
        if len(sys.argv) != 3 or "/" not in sys.argv[2]:
            print("usage: test_check_conventions_git.py --shard INDEX/COUNT", file=sys.stderr)
            raise SystemExit(2)
        try:
            shard_index, shard_count = (int(part) for part in sys.argv[2].split("/", 1))
            suite = conventions_git_test_shard(shard_index, shard_count)
        except ValueError as error:
            print(f"invalid shard: {error}", file=sys.stderr)
            raise SystemExit(2)
        result = unittest.TextTestRunner().run(suite)
        raise SystemExit(0 if result.wasSuccessful() else 1)
    unittest.main()
