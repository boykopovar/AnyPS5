import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from check_conventions import Check

DEBT = "docs/dev/debt/libSceExample.md"
FRAGMENT = "docs/dev/debt/changes/example.md"
LINK = "../../../core/libs/prx/libSceExample/Export.cpp"
OTHER = "../../../core/libs/prx/libSceOther/Export.cpp"
BASE = (f"# libSceExample technical debt\n\n### Silent stubs\n\n"
        f"- [sceExampleA]({LINK}) (libSceExample) - returns 0\n"
        f"- [sceExampleB]({LINK}) (libSceExample) - returns 0 without reading its argument\n")
MOVED = (f"# libSceExample technical debt\n\n### Silent stubs\n\n"
         f"- [sceExampleB]({LINK}) (libSceExample) - returns 0 without reading its argument\n")
INDEX = "docs/dev/TechnicalDebt.md"
TOOL = "../../tools/example.py"
INDEX_BASE = ("# Project technical debt\n\n#### Fragments\n\n### Functional\n\n"
              f"- [Example tool]({TOOL}) does not handle every input\n")


DEBT_FRAGMENTS_TEST_SHARDS = 4


def iter_test_cases(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from iter_test_cases(test)
        else:
            yield test


def discovered_test_cases():
    suite = unittest.defaultTestLoader.loadTestsFromModule(sys.modules[__name__])
    return sorted(iter_test_cases(suite), key=lambda test: test.id())


def debt_fragments_test_shard(shard, shard_count=DEBT_FRAGMENTS_TEST_SHARDS):
    if shard_count <= 0 or shard < 0 or shard >= shard_count:
        raise ValueError("shard index must be within the shard count")
    tests = discovered_test_cases()
    return unittest.TestSuite(test for index, test in enumerate(tests) if index % shard_count == shard)


class TestShardTests(unittest.TestCase):
    def test_shards_discover_each_case_once(self):
        discovered = [test.id() for test in discovered_test_cases()]
        sharded = [test.id() for shard in range(DEBT_FRAGMENTS_TEST_SHARDS)
                   for test in iter_test_cases(debt_fragments_test_shard(shard))]
        self.assertEqual(sorted(sharded), sorted(discovered))
        self.assertEqual(len(sharded), len(set(sharded)))
        self.assertTrue(all(len(list(iter_test_cases(debt_fragments_test_shard(shard)))) > 0
                            for shard in range(DEBT_FRAGMENTS_TEST_SHARDS)))


class DebtFragmentTests(unittest.TestCase):
    def check(self, fragment):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)

            def git(*args):
                return subprocess.run(["git", "-c", f"safe.directory={root}", "-c", "user.name=Conventions Test",
                                       "-c", "user.email=test@example.com", "-c", "commit.gpgsign=false", *args],
                                      cwd=root, capture_output=True, check=True, encoding="utf-8").stdout

            def write(name, text):
                (root / name).parent.mkdir(parents=True, exist_ok=True)
                (root / name).write_bytes(text.encode("utf-8"))

            git("init", "-q")
            git("config", "core.safecrlf", "false")
            write(DEBT, BASE)
            write(INDEX, INDEX_BASE)
            write("tools/example.py", "pass\n")
            for library in ("libSceExample", "libSceOther"):
                write(f"core/libs/prx/{library}/Export.cpp", "int x;\n")
            git("add", ".")
            git("commit", "-qm", "docs: add base")
            write(FRAGMENT, fragment)
            git("add", ".")
            git("commit", "-qm", "docs(debt): add a fragment")
            head = git("rev-parse", "HEAD").strip()
            base = git("rev-parse", "HEAD~1").strip()
            previous = Path.cwd()
            try:
                os.chdir(root)
                check = Check(base, head)
                check.docs()
                check.debt_fragments()
            finally:
                os.chdir(previous)
        return check.findings

    def test_a_fragment_that_applies_passes_with_links_relative_to_the_debt_files(self):
        self.assertEqual(self.check(f"# libSceExample\n\n## add Silent stubs\n\n- [sceExampleC]({LINK}) (libSceExample) - returns 1\n\n"
                                    "## remove [sceExampleA]\n"), [])

    def test_a_target_that_is_not_one_entry_is_an_error(self):
        findings = self.check("# libSceExample\n\n## remove returns 0\n")
        self.assertEqual([(rule, path, line) for rule, path, line, _ in findings], [("debt-fragment", FRAGMENT, 3)])
        self.assertIn("matches 2 entries", findings[0][3])

    def test_two_changes_to_one_entry_in_a_fragment_are_an_error(self):
        findings = self.check(f"# libSceExample\n\n## change [sceExampleA]\n\n- [sceExampleA]({LINK}) (libSceExample) - returns 1\n\n"
                              f"## change [sceExampleA]\n\n- [sceExampleA]({LINK}) (libSceExample) - returns 2\n")
        self.assertEqual([(rule, path, line) for rule, path, line, _ in findings], [("debt-fragment", FRAGMENT, 3)])
        self.assertIn("name each entry once per fragment", findings[0][3])

    def test_a_change_and_a_remove_of_one_entry_are_an_error(self):
        findings = self.check(f"# libSceExample\n\n## change [sceExampleA]\n\n- [sceExampleA]({LINK}) (libSceExample) - returns 1\n\n"
                              f"## remove [sceExampleA]\n")
        self.assertEqual([(rule, path, line) for rule, path, line, _ in findings], [("debt-fragment", FRAGMENT, 3)])
        self.assertIn("both target the same", findings[0][3])

    def test_an_entry_for_another_library_is_in_the_wrong_file(self):
        findings = self.check(f"# libSceExample\n\n## add Silent stubs\n\n- [sceOtherA]({OTHER}) (libSceOther) - returns 0\n")
        self.assertEqual(findings, [("debt-file", FRAGMENT, 3, "docs/dev/debt/libSceOther.md")])

    def test_a_link_to_a_missing_file_is_reported(self):
        findings = self.check("# libSceExample\n\n## add Silent stubs\n\n- [sceExampleD](../../../core/libs/prx/libSceExample/Gone.cpp) (libSceExample) - throws\n")
        self.assertEqual(findings, [("doc-link", FRAGMENT, 5, "../../../core/libs/prx/libSceExample/Gone.cpp")])


    def test_a_technical_debt_fragment_resolves_links_from_the_index(self):
        self.assertEqual(self.check(f"# TechnicalDebt\n\n## change does not handle every input\n\n"
                                    f"- [Example tool]({TOOL}) rejects empty input\n"), [])

    def test_a_technical_debt_fragment_with_a_byte_order_mark_resolves_links_from_the_index(self):
        self.assertEqual(self.check(f"﻿# TechnicalDebt\n\n## change does not handle every input\n\n"
                                    f"- [Example tool]({TOOL}) rejects empty input\n"), [])

    def test_a_technical_debt_fragment_link_relative_to_the_library_files_is_reported(self):
        findings = self.check("# TechnicalDebt\n\n## change does not handle every input\n\n"
                              "- [Example tool](../../../tools/example.py) rejects empty input\n")
        self.assertEqual(findings, [("doc-link", FRAGMENT, 5, "../../../tools/example.py")])

    def test_each_section_of_a_fragment_resolves_links_from_its_own_debt_file(self):
        self.assertEqual(self.check(f"# libSceExample\n\n## add Silent stubs\n\n- [sceExampleC]({LINK}) (libSceExample) - returns 1\n\n"
                                    f"# TechnicalDebt\n\n## change does not handle every input\n\n"
                                    f"- [Example tool]({TOOL}) rejects empty input\n"), [])

    def test_a_technical_debt_fragment_resolves_anchors_in_the_index(self):
        findings = self.check(f"# TechnicalDebt\n\n## change does not handle every input\n\n"
                              f"- [Example tool]({TOOL}) rejects empty input, see [fragments](#fragments) "
                              f"and [missing](TechnicalDebt.md#missing)\n")
        self.assertEqual(findings, [("doc-anchor", FRAGMENT, 5, "TechnicalDebt.md#missing")])


    def check_against_target(self, main_files, head_files, shared=None, settings=()):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)

            def git(*args):
                return subprocess.run(["git", "-c", f"safe.directory={root}", "-c", "user.name=Conventions Test",
                                       "-c", "user.email=test@example.com", "-c", "commit.gpgsign=false", *args],
                                      cwd=root, capture_output=True, check=True, encoding="utf-8").stdout

            def commit(files, message):
                for name, text in files.items():
                    (root / name).parent.mkdir(parents=True, exist_ok=True)
                    (root / name).write_bytes(text.encode("utf-8"))
                git("add", "-A")
                git("commit", "-qm", message)
                return git("rev-parse", "HEAD").strip()

            git("init", "-q")
            git("config", "core.safecrlf", "false")
            for key, value in settings:
                git("config", key, value)
            fork = commit({DEBT: BASE, INDEX: INDEX_BASE, "tools/example.py": "pass\n",
                           "core/libs/prx/libSceExample/Export.cpp": "int x;\n", **(shared or {})}, "docs: add base")
            target = commit(main_files, "docs(debt): change main") if main_files else fork
            git("checkout", "-q", fork)
            head = commit(head_files, "docs(debt): change the pull request")
            previous = Path.cwd()
            try:
                os.chdir(root)
                check = Check(target, head)
                check.debt_fragments()
            finally:
                os.chdir(previous)
        return check.findings

    def test_a_fragment_whose_entry_main_moved_since_the_branch_point_is_an_error(self):
        findings = self.check_against_target(
            {DEBT: MOVED},
            {FRAGMENT: f"# libSceExample\n\n## change [sceExampleA]\n\n- [sceExampleA]({LINK}) (libSceExample) - returns 1\n"})
        self.assertEqual([(rule, path, line) for rule, path, line, _ in findings], [("debt-fragment", FRAGMENT, 3)])
        self.assertIn("matches 0 entries of libSceExample", findings[0][3])

    def test_a_debt_file_change_that_breaks_a_pending_fragment_is_an_error(self):
        pending = f"# libSceExample\n\n## change [sceExampleA]\n\n- [sceExampleA]({LINK}) (libSceExample) - returns 1\n"
        findings = self.check_against_target(None, {DEBT: MOVED}, shared={FRAGMENT: pending})
        self.assertEqual([(rule, path, line) for rule, path, line, _ in findings], [("debt-fragment", FRAGMENT, 3)])

    def test_a_fragment_that_already_fails_on_main_is_not_blamed_on_another_change(self):
        findings = self.check_against_target(
            None, {DEBT: BASE + f"- [sceExampleC]({LINK}) (libSceExample) - returns 2\n"},
            shared={FRAGMENT: "# libSceExample\n\n## remove returns 0\n"})
        self.assertEqual(findings, [])

    def test_a_file_changed_on_both_sides_is_checked_as_the_merge_leaves_it(self):
        def entry(name, value=0):
            return f"- [sceExample{name}]({LINK}) (libSceExample) - returns {value}\n"

        def fragment(library, *names):
            return f"# {library}\n" + "".join(f"\n## change [sceExample{name}]\n\n{entry(name, 1)}" for name in names)

        both = BASE.replace("without reading", "after reading")
        libraries = {
            "libSceAdded": (None, BASE, BASE + entry("Own")),
            "libSceEntry": (BASE, BASE, BASE.replace("returns 0\n", "returns 2\n")),
            "libSceHeading": (BASE, BASE, BASE.replace("### Silent stubs", "### Stubs")),
            "libSceRemoved": (BASE, BASE, MOVED),
            "libSceSamePlace": (BASE, both, both + entry("Own")),
        }
        changes = "docs/dev/debt/changes"
        shared = {f"docs/dev/debt/{name}.md": before for name, (before, _, _) in libraries.items() if before}
        main = {f"docs/dev/debt/{name}.md": target + entry("New") for name, (_, target, _) in libraries.items()}
        main.update({f"{changes}/{name}.md": fragment(name, "A", "B", "New") for name in libraries})
        head = {f"docs/dev/debt/{name}.md": branch for name, (_, _, branch) in libraries.items()}

        shared[FRAGMENT] = fragment("libSceExample", "A", "B")
        main.update({FRAGMENT: fragment("libSceExample", "B"), f"{changes}/moved.md": fragment("libSceExample", "A")})
        head[FRAGMENT] = shared[FRAGMENT].removesuffix("1\n") + "2\n"

        main[INDEX] = INDEX_BASE.replace("every input", "empty input") + "- [Second tool](../../tools/second.py) is not tested\n"
        main[f"{changes}/conflict.md"] = "# TechnicalDebt\n\n## remove [Second tool]\n"
        head[INDEX] = INDEX_BASE.replace("every input", "long input")

        findings = self.check_against_target(main, head, shared, settings=[("merge.conflictStyle", "diff3")])
        self.assertEqual([(rule, path, line) for rule, path, line, _ in findings],
                         [("debt-fragment", f"{changes}/conflict.md", 3), ("debt-fragment", f"{changes}/libSceRemoved.md", 3)])

    def test_a_library_fragment_resolves_anchors_in_its_debt_file(self):
        findings = self.check(f"# libSceExample\n\n## add Silent stubs\n\n- [sceExampleC]({LINK}) (libSceExample) - returns 1, "
                              "see [stubs](#silent-stubs) and [missing](#missing)\n")
        self.assertEqual(findings, [("doc-anchor", FRAGMENT, 5, "#missing")])


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--shard":
        if len(sys.argv) != 3 or "/" not in sys.argv[2]:
            print("usage: test_check_conventions_debt_fragments.py --shard INDEX/COUNT", file=sys.stderr)
            raise SystemExit(2)
        try:
            shard_index, shard_count = (int(part) for part in sys.argv[2].split("/", 1))
            suite = debt_fragments_test_shard(shard_index, shard_count)
        except ValueError as error:
            print(f"invalid shard: {error}", file=sys.stderr)
            raise SystemExit(2)
        result = unittest.TextTestRunner().run(suite)
        raise SystemExit(0 if result.wasSuccessful() else 1)
    unittest.main()
