import io
import os
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import debt_split

TOOL = Path(__file__).resolve().parents[1] / "debt_split.py"
INDEX = "docs/dev/TechnicalDebt.md"

A_STUB = "- [libSceA](../../core/libs/prx/libSceA/Export.cpp) - `sceAOne` returns 0"
A_FUNCTIONAL = "- `sceATwo` in [libSceA](../../core/libs/prx/libSceA/src/Two.cpp) ignores its flags\n  - flag 1 is unknown"
B_STUB = "- [libSceB](../../core/libs/prx/libSceB/Export.cpp) - `sceBOne` returns 0"
C_STUB = "- [libSceC](../../core/libs/prx/libSceC/Export.cpp) - `sceCOne` returns 0"
SHADER = "- [Recompiler](../../core/shader/recompiler/Lower.cpp) rounds once, pinned in [a test](../../core/libs/prx/libSceA/tests/Round.cpp)"
SHARED = "- A limitation of every library, see [architecture](ARCHITECTURE.md)"


def index(stubs, functional):
    return ("# Project technical debt\n\n### Build\n\n- A toolchain limitation\n\n### Silent stubs\n\n"
            "Everything throws, except:\n\n" + "\n".join(stubs) + "\n\n### Functional\n\n" + "\n".join(functional) + "\n")


ORIGINAL = index([A_STUB, B_STUB, C_STUB], [A_FUNCTIONAL, SHADER, SHARED])


class DebtSplitTests(unittest.TestCase):


    def test_relink_escaped_first_backtick_in_run(self):
        source = "docs/dev/TechnicalDebt.md"
        destination = "docs/dev/debt/libSceA.md"

        original = (
            "prefix \\``[example](../../core/sample.cpp)` "
            "[real](../../core/real.cpp)"
        )
        expected = (
            "prefix \\``[example](../../core/sample.cpp)` "
            "[real](../../../core/real.cpp)"
        )

        self.assertEqual(
            debt_split.relink(original, source, destination),
            expected,
        )

    def test_relink_escaped_backticks_do_not_hide_links(self):
        source = "docs/dev/TechnicalDebt.md"
        destination = "docs/dev/debt/libSceA.md"

        original = r"\`[real](../../core/example.cpp)\`"
        expected = r"\`[real](../../../core/example.cpp)\`"

        self.assertEqual(
            debt_split.relink(original, source, destination),
            expected,
        )

    def test_relink_invalid_backtick_fence(self):
        source = "docs/dev/TechnicalDebt.md"
        destination = "docs/dev/debt/libSceA.md"

        cases = [
            (
                "```[example](../../core/sample.cpp)```\n"
                "[real](../../core/example.cpp)",
                "```[example](../../core/sample.cpp)```\n"
                "[real](../../../core/example.cpp)",
            ),
            (
                "```code``` and [real](../../core/real.cpp)\n"
                "[later](../../core/later.cpp)",
                "```code``` and [real](../../../core/real.cpp)\n"
                "[later](../../../core/later.cpp)",
            ),
        ]

        for original, expected in cases:
            with self.subTest(original=original):
                self.assertEqual(
                    debt_split.relink(original, source, destination),
                    expected,
                )

    def test_relink_escaped_backslash_before_code_span(self):
        source = "docs/dev/TechnicalDebt.md"
        destination = "docs/dev/debt/libSceA.md"

        original = (
            "\\\\`[code](../../core/a.cpp)` "
            "and [real](../../core/b.cpp)"
        )
        expected = (
            "\\\\`[code](../../core/a.cpp)` "
            "and [real](../../../core/b.cpp)"
        )

        self.assertEqual(
            debt_split.relink(original, source, destination),
            expected,
        )

    def test_relink_preserves_inline_code(self):
        source = "docs/dev/TechnicalDebt.md"
        destination = "docs/dev/debt/example.md"

        for marker in ("`", "``", "```"):
            original = f"{marker}[example](../../core/test.cpp){marker}"
            self.assertEqual(
                debt_split.relink(original, source, destination),
                original,
            )

    def test_relink_rewrites_links_outside_inline_code(self):
        source = "docs/dev/TechnicalDebt.md"
        destination = "docs/dev/debt/example.md"

        original = (
            "`[code](../../core/test.cpp)` "
            "and [real](../../core/real.cpp)"
        )
        expected = (
            "`[code](../../core/test.cpp)` "
            "and [real](../../../core/real.cpp)"
        )

        self.assertEqual(
            debt_split.relink(original, source, destination),
            expected,
        )

    def test_relink_preserves_code_after_real_link(self):
        source = "docs/dev/TechnicalDebt.md"
        destination = "docs/dev/debt/example.md"

        original = (
            "[real](../../core/real.cpp) "
            "and `[code](../../core/test.cpp)`"
        )
        expected = (
            "[real](../../../core/real.cpp) "
            "and `[code](../../core/test.cpp)`"
        )

        self.assertEqual(
            debt_split.relink(original, source, destination),
            expected,
        )

    def test_relink_preserves_tilde_fenced_code(self):
        source = "docs/dev/TechnicalDebt.md"
        destination = "docs/dev/debt/example.md"

        original = (
            "~~~\n"
            "[code](../../core/a.cpp)\n"
            "~~~\n"
            "[real](../../core/b.cpp)"
        )
        expected = (
            "~~~\n"
            "[code](../../core/a.cpp)\n"
            "~~~\n"
            "[real](../../../core/b.cpp)"
        )

        self.assertEqual(
            debt_split.relink(original, source, destination),
            expected,
        )

    def test_relink_keeps_link_titles(self):
        source = "docs/dev/TechnicalDebt.md"
        destination = "docs/dev/debt/example.md"

        for title in ('"t"', "'t'", "(t)"):
            with self.subTest(title=title):
                self.assertEqual(
                    debt_split.relink(f"[a](../../core/x.cpp {title})", source, destination),
                    f"[a](../../../core/x.cpp {title})",
                )


    def test_relink_keeps_link_titles_with_escaped_delimiters(self):
        source = "docs/dev/TechnicalDebt.md"
        destination = "docs/dev/debt/example.md"
        for title in (r'"a \"quote\""', r"'it\'s'", r"(a \(b\))"):
            with self.subTest(title=title):
                self.assertEqual(
                    debt_split.relink(f"[a](../../core/x.cpp {title})", source, destination),
                    f"[a](../../../core/x.cpp {title})",
                )

    def test_relink_keeps_whitespace_after_link_titles(self):
        source = "docs/dev/TechnicalDebt.md"
        destination = "docs/dev/debt/example.md"
        for link in ('../../core/x.cpp "t" ', "<../../core/x.cpp> 't'	", "../../core/x.cpp (t)  "):
            with self.subTest(link=link):
                self.assertEqual(
                    debt_split.relink(f"[a]({link})", source, destination),
                    f"[a]({link.replace('../../', '../../../')})",
                )

    def test_split_preserves_root_relative_links(self):
        targets = ("/AnyPS5/guide.html#usage", "/images/example.png", "/")
        references = " ".join(f"[reference]({target})" for target in targets)
        self.write(INDEX, ORIGINAL.replace(A_STUB, A_STUB + " " + references))
        self.split()
        moved = self.read("docs/dev/debt/libSceA.md")
        for target in targets:
            with self.subTest(target=target):
                self.assertIn(f"[reference]({target})", moved)
        self.assertIn("../../../core/libs/prx/libSceA/Export.cpp", moved)

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name)
        self.git("init", "-q", "-b", "main")
        self.git("config", "core.safecrlf", "false")
        self.write(INDEX, ORIGINAL)

    def tearDown(self):
        self.directory.cleanup()

    def git(self, *args, check=True):
        return subprocess.run(
            ["git", "-c", "user.name=Debt Test", "-c", "user.email=test@example.com", "-c", "commit.gpgsign=false",
             "-c", "maintenance.auto=false", *args],
            cwd=self.root, capture_output=True, text=True, check=check,
            env={**os.environ, "GIT_EDITOR": "true"},
        )

    def write(self, path, text):
        (self.root / path).parent.mkdir(parents=True, exist_ok=True)
        (self.root / path).write_text(text, encoding="utf-8")

    def read(self, path):
        return (self.root / path).read_text(encoding="utf-8")

    def tool(self, command):
        return subprocess.run([sys.executable, str(TOOL), command], cwd=self.root, capture_output=True, text=True,
                              encoding="utf-8", timeout=20)

    def split(self):
        directory, streams = os.getcwd(), (sys.stdout, sys.stderr)
        os.chdir(self.root)
        try:
            with open(os.devnull, "w", encoding="utf-8") as sink:
                sys.stdout = sys.stderr = sink
                debt_split.main(["split"])
        finally:
            os.chdir(directory)
            sys.stdout, sys.stderr = streams

    def commit(self, message):
        self.git("add", "-A")
        self.git("commit", "-qm", message)

    def test_non_utf8_inputs_name_the_file(self):
        (self.root / INDEX).write_bytes(b"\xff\xfe")
        result = self.tool("split")
        self.assertEqual(result.returncode, 2)
        expected = str((self.root / INDEX).resolve()).replace("\\", "/").casefold()
        self.assertIn(expected, result.stderr.replace("\\", "/").casefold())
        self.assertIn("utf-8", result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        self.write(INDEX, ORIGINAL)
        debt = self.root / debt_split.debt_file("libSceA")
        debt.parent.mkdir(parents=True, exist_ok=True)
        debt.write_bytes(b"\xff\xfe")
        result = self.tool("split")
        self.assertEqual(result.returncode, 2)
        expected = str(debt.resolve()).replace("\\", "/").casefold()
        self.assertIn(expected, result.stderr.replace("\\", "/").casefold())
        self.assertIn("utf-8", result.stderr)
        self.assertNotIn("Traceback", result.stderr)

    def test_split_preserves_external_urls_and_rewrites_local_links(self):
        links = ["HTTPS://example.test/guide#intro", "//example.test/guide#intro",
                 "https://example.test/guide", "MAILTO:author@example.test"]
        references = " ".join(f"[reference]({target})" for target in links)
        self.write(INDEX, ORIGINAL.replace(A_STUB, A_STUB + " " + references
                   + " [local](ARCHITECTURE.md#layout)"))
        self.split()
        moved = self.read("docs/dev/debt/libSceA.md")
        for target in links:
            with self.subTest(target=target):
                self.assertIn(f"[reference]({target})", moved)
        self.assertIn("[local](../ARCHITECTURE.md#layout)", moved)
        self.assertIn("../../../core/libs/prx/libSceA/Export.cpp", moved)

    def test_split_rewrites_angle_bracket_destinations_inside_their_brackets(self):
        links = {"<ARCHITECTURE.md>": "<../ARCHITECTURE.md>",
                 "<user guide.md#first steps>": "<../user guide.md#first steps>",
                 "<a\\>b.md>": "<../a\\>b.md>",
                 "<https://example.test/guide>": "<https://example.test/guide>",
                 "</AnyPS5/guide.html>": "</AnyPS5/guide.html>"}
        references = " ".join(f"[reference]({target})" for target in links)
        self.write(INDEX, ORIGINAL.replace(A_STUB, A_STUB + " " + references))
        self.split()
        moved = self.read("docs/dev/debt/libSceA.md")
        for target, expected in links.items():
            with self.subTest(target=target):
                self.assertIn(f"[reference]({expected})", moved)
        self.assertNotIn("../<", moved)

    def test_split_moves_entries_by_their_first_core_link(self):
        self.split()
        self.assertEqual(self.read("docs/dev/debt/libSceA.md"),
                         "# libSceA technical debt\n\n### Silent stubs\n\n" + A_STUB.replace("../../", "../../../") +
                         "\n\n### Functional\n\n" + A_FUNCTIONAL.replace("../../", "../../../") + "\n")
        self.assertIn(SHADER.replace("../../", "../../../"), self.read("docs/dev/debt/shader.md"))
        text = self.read(INDEX)
        for entry in (A_STUB, B_STUB, C_STUB, SHADER):
            self.assertNotIn(entry.split(" - ")[0], text)
        for kept in ("- A toolchain limitation", "Everything throws, except:", SHARED, "### Silent stubs", "[debt](debt/)"):
            self.assertIn(kept, text)
        for path in (INDEX, "docs/dev/debt/libSceA.md"):
            self.assertNotIn(b"\r", (self.root / path).read_bytes())


    def test_split_validates_all_destinations_before_writing_any(self):
        index_before = (self.root / INDEX).read_bytes()
        b_path = self.root / "docs/dev/debt/libSceB.md"
        b_path.parent.mkdir(parents=True, exist_ok=True)
        invalid_b = b"# libSceB technical debt\n\n\xff\n"
        b_path.write_bytes(invalid_b)

        result = self.tool("split")
        self.assertEqual(result.returncode, 2)
        self.assertIn("libSceB.md", result.stderr)
        self.assertFalse((self.root / "docs/dev/debt/libSceA.md").exists())
        self.assertEqual(b_path.read_bytes(), invalid_b)
        self.assertEqual((self.root / INDEX).read_bytes(), index_before)

        self.write("docs/dev/debt/libSceB.md", "# libSceB technical debt\n\n### Silent stubs\n\n")
        repaired = self.tool("split")
        self.assertEqual(repaired.returncode, 0, repaired.stdout + repaired.stderr)
        a = self.read("docs/dev/debt/libSceA.md")
        self.assertEqual(a.count(A_STUB.replace("../../", "../../../")), 1)

    def test_split_again_appends_to_existing_files(self):
        self.split()
        moved = self.read("docs/dev/debt/libSceA.md")
        extra = "- [libSceA](../../core/libs/prx/libSceA/Three.cpp) - `sceAThree` returns 0"
        self.write(INDEX, self.read(INDEX).replace("Everything throws, except:\n", "Everything throws, except:\n\n" + extra))
        result = self.tool("split")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(result.stdout.split(), ["docs/dev/debt/libSceA.md"])
        stub = A_STUB.replace("../../", "../../../")
        self.assertEqual(self.read("docs/dev/debt/libSceA.md"), moved.replace(stub, stub + "\n" + extra.replace("../../", "../../../")))
        self.assertEqual(self.read(INDEX).count("[debt](debt/)"), 1)

    @unittest.skipIf(os.name == "nt", "Windows paths cannot end in a space")
    def test_split_runs_in_a_checkout_whose_path_ends_in_a_space(self):
        self.root = Path(self.directory.name) / "checkout "
        self.root.mkdir()
        self.git("init", "-q", "-b", "main")
        self.write(INDEX, ORIGINAL)
        result = self.tool("split")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("docs/dev/debt/libSceA.md", result.stdout.split())
        self.assertNotIn(A_STUB.split(" - ")[0], self.read(INDEX))

    def rebase(self, stubs, functional):
        self.commit("docs: record technical debt")
        self.git("checkout", "-qb", "change")
        self.write(INDEX, index(stubs, functional))
        self.git("commit", "-qam", "feat: change debt")
        self.git("checkout", "-q", "main")
        self.split()
        self.commit("docs: split technical debt")
        self.git("checkout", "-q", "change")
        rebase = self.git("rebase", "main", check=False)
        self.assertNotEqual(rebase.returncode, 0, rebase.stdout + rebase.stderr)
        return self.tool("resolve")

    def test_resolve_moves_added_edited_and_removed_entries(self):
        added = "- [libSceA](../../core/libs/prx/libSceA/Export.cpp) - `sceAFour` returns 0"
        edited = B_STUB + " and logs once"
        result = self.rebase([A_STUB, added, edited], [A_FUNCTIONAL, SHADER, SHARED])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(sorted(result.stdout.split()),
                         ["docs/dev/debt/libSceA.md", "docs/dev/debt/libSceB.md", "docs/dev/debt/libSceC.md"])
        self.assertEqual(self.git("diff", "--name-only", "--diff-filter=U").stdout, "")
        for path in (INDEX, "docs/dev/debt/libSceA.md"):
            self.assertNotIn(b"\r", (self.root / path).read_bytes())
        self.git("rebase", "--continue")
        a = self.read("docs/dev/debt/libSceA.md")
        self.assertLess(a.index("`sceAOne`"), a.index("`sceAFour`"))
        self.assertLess(a.index("`sceAFour`"), a.index("### Functional"))
        self.assertIn(edited.replace("../../", "../../../"), self.read("docs/dev/debt/libSceB.md"))
        self.assertFalse((self.root / "docs/dev/debt/libSceC.md").exists())
        self.assertEqual(self.read(INDEX), self.git("show", "main:" + INDEX).stdout)

    def test_resolve_moves_unchanged_entry_to_functional(self):
        result = self.rebase([A_STUB, B_STUB], [C_STUB, A_FUNCTIONAL, SHADER, SHARED])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(self.git("diff", "--name-only", "--diff-filter=U").stdout, "")
        self.git("rebase", "--continue")
        self.assertEqual(self.read("docs/dev/debt/libSceC.md"),
                         "# libSceC technical debt\n\n### Functional\n\n" + C_STUB.replace("../../", "../../../") + "\n")
        self.assertEqual(result.stdout.split(), ["docs/dev/debt/libSceC.md"])
        self.assertEqual(self.read(INDEX), self.git("show", "main:" + INDEX).stdout)

    def test_resolve_moves_unchanged_entry_to_silent_stubs(self):
        result = self.rebase([A_STUB, B_STUB, C_STUB, A_FUNCTIONAL], [SHADER, SHARED])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(self.git("diff", "--name-only", "--diff-filter=U").stdout, "")
        self.git("rebase", "--continue")
        self.assertEqual(self.read("docs/dev/debt/libSceA.md"),
                         "# libSceA technical debt\n\n### Silent stubs\n\n" + A_STUB.replace("../../", "../../../") +
                         "\n" + A_FUNCTIONAL.replace("../../", "../../../") + "\n")
        self.assertEqual(result.stdout.split(), ["docs/dev/debt/libSceA.md"])
        self.assertEqual(self.read(INDEX), self.git("show", "main:" + INDEX).stdout)

    def test_resolve_refuses_changes_to_lines_that_stay_in_the_index(self):
        result = self.rebase([A_STUB, B_STUB, C_STUB], [A_FUNCTIONAL, SHADER, SHARED + " too"])
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("resolve those by hand", result.stderr)
        self.assertIn("<<<<<<<", self.read(INDEX))

    def test_resolve_refuses_an_entry_main_changed_too(self):
        self.commit("docs: record technical debt")
        self.git("checkout", "-qb", "change")
        self.write(INDEX, index([A_STUB, B_STUB + " here", C_STUB], [A_FUNCTIONAL, SHADER, SHARED]))
        self.git("commit", "-qam", "feat: change b")
        self.git("checkout", "-q", "main")
        self.split()
        self.commit("docs: split technical debt")
        path = "docs/dev/debt/libSceB.md"
        self.write(path, self.read(path).replace("returns 0", "returns 1"))
        self.git("commit", "-qam", "docs: change b")
        self.git("checkout", "-q", "change")
        self.assertNotEqual(self.git("rebase", "main", check=False).returncode, 0)
        result = self.tool("resolve")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("entry not found", result.stderr)

    def test_resolve_needs_a_conflict(self):
        self.commit("docs: record technical debt")
        result = self.tool("resolve")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("not in a three-way conflict", result.stderr)

    def test_resolve_preserves_entries_inserted_before_the_first_existing_entry(self):
        first = "- [libSceA](../../core/libs/prx/libSceA/First.cpp) - `sceAFirst` returns 0"
        second = "- [libSceA](../../core/libs/prx/libSceA/Second.cpp) - `sceASecond` returns 0"
        result = self.rebase([first, second, A_STUB, B_STUB, C_STUB], [A_FUNCTIONAL, SHADER, SHARED])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.git("rebase", "--continue")
        self.assertEqual(self.read("docs/dev/debt/libSceA.md"),
                         "# libSceA technical debt\n\n### Silent stubs\n\n" +
                         "\n".join(entry.replace("../../", "../../../") for entry in (first, second, A_STUB)) +
                         "\n\n### Functional\n\n" + A_FUNCTIONAL.replace("../../", "../../../") + "\n")
        self.assertEqual(self.read(INDEX), self.git("show", "main:" + INDEX).stdout)

    def test_resolve_places_an_entry_inserted_at_the_top_of_a_later_section(self):
        added = "- [libSceA](../../core/libs/prx/libSceA/Added.cpp) - `sceAAdded` returns 0"
        result = self.rebase([A_STUB, B_STUB, C_STUB], [added, A_FUNCTIONAL, SHADER, SHARED])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.git("rebase", "--continue")
        self.assertEqual(self.read("docs/dev/debt/libSceA.md"),
                         "# libSceA technical debt\n\n### Silent stubs\n\n" + A_STUB.replace("../../", "../../../") +
                         "\n\n### Functional\n\n" +
                         "\n".join(entry.replace("../../", "../../../") for entry in (added, A_FUNCTIONAL)) + "\n")

    def test_resolve_preserves_an_entry_moved_before_another_in_its_file(self):
        first = "- [libSceA](../../core/libs/prx/libSceA/First.cpp) - first limitation"
        second = "- [libSceA](../../core/libs/prx/libSceA/Second.cpp) - second limitation"
        self.write(INDEX, index([first, second], []))
        self.git("add", "--", INDEX)
        self.git("commit", "-qm", "docs: record ordered debt")
        self.git("checkout", "-qb", "reorder")
        self.write(INDEX, index([second, first], []))
        self.git("commit", "-qam", "docs: reorder debt")
        self.git("checkout", "-q", "main")
        result = self.tool("split")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.git("add", "-A")
        self.git("commit", "-qm", "docs: split technical debt")
        self.git("checkout", "-q", "reorder")
        result = self.git("rebase", "main", check=False)
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        result = self.tool("resolve")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.git("rebase", "--continue")
        self.assertEqual(self.read("docs/dev/debt/libSceA.md"),
                         "# libSceA technical debt\n\n### Silent stubs\n\n" +
                         "\n".join(entry.replace("../../", "../../../") for entry in (second, first)) + "\n")

    def test_apply_changes_preserve_original_occurrences_and_upstream_entries(self):
        a = "- [libSceA](../../core/libs/prx/libSceA/A.cpp) - a"
        b = "- [libSceA](../../core/libs/prx/libSceA/B.cpp) - b"
        c = "- [libSceA](../../core/libs/prx/libSceA/C.cpp) - c"
        u, v = "- upstream first", "- upstream last"
        cases = (
            ([a, b], [a, b], [b, a], [b, a]),
            ([a, b, c], [a, u, b, c, v], [c, a, b], [c, a, u, b, v]),
            ([a, b, a], [a, u, b, a, v], [a, a, b], [a, a, u, b, v]),
            ([a, b, c, a], [a, u, b, c, a, v], [a, c, a, b], [a, c, a, u, b, v]),
            ([a, b, a], [a, u, b, a, v], [b, a], [u, b, a, v]),
            ([a, b, a], [a, u, b, a, v], [a, b], [a, u, b, v]),
            ([a, b, a], [a, u, b, a, v], [a, b, a + " revised"], [a, u, b, a + " revised", v]),
            ([a, b, a], [a, u, b, a, v], [a, b, a, c], [a, u, b, a, c, v]),
            ([a, b], [a, u, b, v], [a, c, c, b], [a, c, c, u, b, v]),
            ([a, b], [a, u, b, v], [], [u, v]),
            ([a, b, a], [a, u, b, a, v], [a + " revised", a, c], [a + " revised", a, u, c, v]),
            ([a, b], [a, u, b + " upstream", v], [a + " revised", b], [a + " revised", u, b + " upstream", v]),
        )
        path = "docs/dev/debt/libSceA.md"
        for before, upstream, after, expected in cases:
            with self.subTest(before=before, after=after):
                self.write(path, "# libSceA technical debt\n\n### Functional\n\n" +
                           "\n".join(entry.replace("../../", "../../../") for entry in upstream) + "\n")
                debt_split.apply_change(self.root, index([], before), index([], after), index([], []))
                self.assertEqual(self.read(path), "# libSceA technical debt\n\n### Functional\n\n" +
                                 "\n".join(entry.replace("../../", "../../../") for entry in expected) + "\n")

    def test_apply_changes_missing_original_does_not_write_files(self):
        original = "# libSceA technical debt\n\n### Silent stubs\n\n" + A_STUB.replace("../../", "../../../") + "\n"
        a_path, b_path = "docs/dev/debt/libSceA.md", "docs/dev/debt/libSceB.md"
        self.write(a_path, original)
        self.write(b_path, "# libSceB technical debt\n\n### Silent stubs\n\n- changed upstream\n")
        before = {path: self.read(path) for path in (a_path, b_path)}
        with self.assertRaises(LookupError):
            debt_split.apply_change(self.root, index([A_STUB, B_STUB], []),
                                    index([A_STUB + " revised", B_STUB + " revised"], []), index([], []))
        self.assertEqual({path: self.read(path) for path in (a_path, b_path)}, before)

    def test_indented_continuation_after_a_blank_line_moves_with_its_entry(self):
        note = "  - sub note about sceAOne"
        self.write(INDEX, "# Project technical debt\n\n### Silent stubs\n\n" + A_STUB + "\n\n" + note + "\n")
        self.split()
        self.assertIn(note, self.read("docs/dev/debt/libSceA.md"))
        self.assertNotIn(note, self.read(INDEX))

    def test_unindented_paragraph_after_a_blank_line_stays_in_the_index(self):
        paragraph = "A plain paragraph after the stubs"
        self.write(INDEX, "# Project technical debt\n\n### Silent stubs\n\n" + A_STUB + "\n\n" + paragraph + "\n")
        self.split()
        self.assertIn(paragraph, self.read(INDEX))
        self.assertNotIn(paragraph, self.read("docs/dev/debt/libSceA.md"))

    def test_read_debt_and_split_accept_utf8_bom(self):
        self.write("docs/dev/debt/libSceA.md", "\ufeff### Silent stubs\n\n- entry 1\n")
        sections = debt_split.read_debt(self.root, "libSceA")
        self.assertEqual(sections, {"Silent stubs": ["- entry 1"]})
        self.write(INDEX, "\ufeff" + ORIGINAL)
        self.split()
        self.assertTrue((self.root / "docs/dev/debt/libSceA.md").is_file())
        self.assertIn("libSceA technical debt", self.read("docs/dev/debt/libSceA.md"))

    def test_split_keeps_blank_line_between_staying_entry_and_paragraph(self):
        paragraph = "A paragraph that belongs to no library."
        self.write(INDEX, "# Project technical debt\n\n### Silent stubs\n\n" + A_STUB
                          + "\n- A toolchain limitation\n\n" + paragraph + "\n")
        self.split()
        self.assertIn("- A toolchain limitation\n\n" + paragraph + "\n", self.read(INDEX))

    def test_main_reconfigures_streams(self):
        class Stream:
            def __init__(self):
                self.encoding = None
                self.errors = None

            def reconfigure(self, encoding=None, errors=None):
                self.encoding = encoding
                self.errors = errors

            def write(self, text):
                pass

            def flush(self):
                pass

        out, err = Stream(), Stream()
        with patch.object(debt_split.sys, "stdout", out), patch.object(debt_split.sys, "stderr", err):
            try:
                debt_split.main([])
            except SystemExit:
                pass
        self.assertEqual(out.encoding, "utf-8")
        self.assertEqual(out.errors, "backslashreplace")
        self.assertEqual(err.encoding, "utf-8")
        self.assertEqual(err.errors, "backslashreplace")

    def test_main_reports_non_git_repository(self):
        with tempfile.TemporaryDirectory() as empty_dir:
            with patch.dict(os.environ, {"GIT_CEILING_DIRECTORIES": str(Path(empty_dir).parent)}):
                with patch("pathlib.Path.cwd", return_value=Path(empty_dir)):
                    with patch("sys.stderr", new_callable=io.StringIO) as stderr:
                        with self.assertRaises(SystemExit) as cm:
                            debt_split.main(["split"])
                        self.assertEqual(cm.exception.code, 2)
                        self.assertIn("not a git repository", stderr.getvalue())

    def test_main_reports_missing_git_executable(self):
        with patch.object(debt_split.subprocess, "run", side_effect=FileNotFoundError(2, "No such file or directory", "git")):
            with patch("sys.stderr", new_callable=io.StringIO) as stderr:
                with self.assertRaises(SystemExit) as cm:
                    debt_split.main(["split"])
                self.assertEqual(cm.exception.code, 2)
                self.assertIn("cannot run git", stderr.getvalue())


    def test_split_keeps_the_note_and_sub_headings_of_an_existing_debt_file(self):
        self.write("docs/dev/debt/libSceA.md", "# libSceA technical debt\n\nA hand-written note that must stay.\n\n"
                   "#### Detail heading\n\n### Silent stubs\n\n" + A_STUB + "\n")
        extra = "- [libSceA](../../core/libs/prx/libSceA/Export.cpp) - `sceAExtra` returns 1"
        self.write(INDEX, "# Project technical debt\n\n### Silent stubs\n\n" + extra + "\n")
        self.split()
        text = self.read("docs/dev/debt/libSceA.md")
        self.assertIn("A hand-written note that must stay.", text)
        self.assertIn("#### Detail heading", text)
        self.assertIn("`sceAExtra` returns 1", text)
        self.assertEqual(text.count(A_STUB), 1)
        self.assertLess(text.index("A hand-written note"), text.index("### Silent stubs"))

    def test_split_keeps_the_paragraphs_and_tables_of_an_existing_debt_file_apart(self):
        existing = ("# libSceA technical debt\n\nA note above the sections\nthat spans two lines.\n\n### Silent stubs\n\n"
                    "- [libSceA](../../../core/libs/prx/libSceA/Export.cpp) - `sceAOne` returns 0\n\n"
                    "A paragraph after the entry.\n\n| Name | NID |\n| --- | --- |\n| `sceAOne` | `abc` |\n\n"
                    "- [libSceA](../../../core/libs/prx/libSceA/Two.cpp) - `sceATwo` ignores its flags\n")
        self.write("docs/dev/debt/libSceA.md", existing)
        extra = "- [libSceA](../../core/libs/prx/libSceA/Export.cpp) - `sceAExtra` returns 1"
        self.write(INDEX, "# Project technical debt\n\n### Silent stubs\n\n" + extra + "\n")
        self.split()
        self.assertEqual(self.read("docs/dev/debt/libSceA.md"),
                         existing + "- [libSceA](../../../core/libs/prx/libSceA/Export.cpp) - `sceAExtra` returns 1\n")

    def test_a_debt_file_with_only_a_note_is_written_and_not_deleted(self):
        debt_split.write_debt(self.root, "libSceA", {}, [], ["A note that belongs to no section."])
        self.assertIn("A note that belongs to no section.", self.read("docs/dev/debt/libSceA.md"))

    def test_split_refuses_an_entry_above_the_first_section_without_writing(self):
        before = self.read(INDEX)
        self.write(INDEX, "# Project technical debt\n\n" + B_STUB + "\n\n### Silent stubs\n\n" + A_STUB + "\n")
        result = self.tool("split")
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn("above the first ### section", result.stderr)
        self.assertFalse((self.root / "docs/dev/debt").exists())
        self.assertNotEqual(before, "")


    def test_parse_groups_headings_entries_and_text(self):
        text = "# libX\n\n### change\n\n- [a](../../../core/libs/prx/libX/a.cpp) (libX) gap\n  continued\n\nplain text\n"
        items = debt_split.parse(text)
        kinds = [kind for kind, _, _ in items]
        self.assertEqual(kinds, ["heading", "heading", "entry", "text"])
        self.assertEqual(items[2][1], "change")
        self.assertIn("continued", items[2][2])
        self.assertEqual(items[3][2], "plain text")


    def test_key_is_set_for_entries_only(self):
        entry = "- [a](../../../core/libs/prx/libX/a.cpp) (libX) gap"
        self.assertIsNone(debt_split.key("heading", "## change"))
        self.assertIsNone(debt_split.key("text", "plain text"))
        self.assertEqual(debt_split.key("entry", entry), debt_split.debt_name(entry))


    def test_debt_file_is_under_debt_dir(self):
        self.assertEqual(debt_split.debt_file("libc"), "docs/dev/debt/libc.md")


    def test_separated_puts_a_blank_between_entries_and_text(self):
        self.assertEqual(debt_split.separated(["- a", "- b", "text"]), ["- a", "- b", "", "text"])
class RelinkUnfencedTests(unittest.TestCase):
    def test_relink_unfenced_rewrites_relative_links_and_keeps_urls(self):
        text = "see [x](../img/x.png) and [y](https://example.com/a) and [z](#anchor)"
        moved = debt_split.relink_unfenced(text, "docs/dev/a.md", "docs/dev/debt/b.md")
        self.assertIn("[x](../../img/x.png)", moved)
        self.assertIn("[y](https://example.com/a)", moved)
        self.assertIn("[z](../a.md#anchor)", moved)


    def test_render_index_separates_headings_and_text_and_ends_with_one_newline(self):
        index = [("heading", "# T"), ("text", "note"), ("heading", "### S"), ("entry", "- a"), ("entry", "- b")]
        self.assertEqual(debt_split.render_index(index), "# T\n\nnote\n\n### S\n\n- a\n- b\n")
        self.assertEqual(debt_split.render_index([("entry", "- a"), ("entry", "- b")]), "- a\n- b\n")


class SectionsOfTests(unittest.TestCase):
    def test_lists_third_level_headings_in_order(self):
        text = "# Title\n\n### Alpha\n- a\n\n### Beta\n- b\n"
        self.assertEqual(debt_split.sections_of(text), ["Alpha", "Beta"])

    def test_section_order_counts_only_actual_third_level_headings(self):
        text = "### Alpha\n#### Details\n##### Examples\n## Part two\n### Alpha\n### Beta\n"
        self.assertEqual(debt_split.sections_of(text), ["Alpha", "Alpha", "Beta"])

    def test_text_without_sections_has_none(self):
        self.assertEqual(debt_split.sections_of("# Title\n- a\nbody\n"), [])
        self.assertEqual(debt_split.sections_of(""), [])


class ReadPreambleTests(unittest.TestCase):
    def write(self, root, text):
        path = root / debt_split.debt_file("lib")
        path.parent.mkdir(parents=True)
        path.write_text(text, encoding="utf-8")

    def test_returns_text_before_the_first_section_without_the_title(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            self.write(root, "# Lib\n\nIntro text.\n\n### Sec\n- a\n")
            self.assertEqual(debt_split.read_preamble(root, "lib"), ["Intro text."])

    def test_second_level_headings_are_kept(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            self.write(root, "# Lib\n## Notes\nbody\n### Sec\n- a\n")
            self.assertEqual(debt_split.read_preamble(root, "lib"), ["## Notes", "body"])

    def test_missing_file_has_no_preamble(self):
        with tempfile.TemporaryDirectory() as name:
            self.assertEqual(debt_split.read_preamble(Path(name), "lib"), [])


class SplitMarkdownTests(unittest.TestCase):
    def test_indented_example_keeps_its_literal_blank_lines(self):
        example = "    first()\n\n      \n\n    last()"
        text = f"### Build\n\n{example}\n\nA separate note.\n\n{A_STUB}\n"
        index, files, _ = debt_split.split(text)
        self.assertEqual(debt_split.render_index(index), f"### Build\n\n{example}\n\nA separate note.\n")
        self.assertEqual(files, {"libSceA": {"Build": [A_STUB.replace("../../", "../../../")]}})

    def test_lazy_prose_with_block_like_prefixes(self):
        for line in (" <5 ms delay", " #hashtag is unsupported", " <https://example.org>", " ####### text", " | is prose"):
            with self.subTest(line=line):
                entry = A_STUB + "\n" + line
                self.assertEqual(debt_split.split("### Build\n" + entry)[1],
                                 {"libSceA": {"Build": [entry.replace("../../", "../../../")]}})
        for line in (" # Heading", " <div>", " <!-- note -->"):
            with self.subTest(line=line):
                index, _, _ = debt_split.split("### Build\n" + A_STUB + "\n" + line)
                self.assertIn(("text", line), index)

    def test_nested_paragraph_keeps_its_lazy_continuation(self):
        for nested in ("- nested text", "1. nested text", "> quoted text", "- > quoted text"):
            with self.subTest(nested=nested):
                entry = A_STUB + "\n  " + nested + "\n continuation"
                self.assertEqual(debt_split.split("### Build\n" + entry)[1],
                                 {"libSceA": {"Build": [entry.replace("../../", "../../../")]}})

    def test_empty_marker_ends_fence_at_section(self):
        for marker in ("-   ", "-     ", "-\t"):
            with self.subTest(marker=marker):
                example = marker + "\n  ~~~\n  sample"
                index, files, order = debt_split.split(f"### Build\n{example}\n### Next\n{B_STUB}\n")
                self.assertIn(("entry", example), index)
                self.assertEqual(order, ["Build", "Next"])
                self.assertEqual(files, {"libSceB": {"Next": [B_STUB.replace("../../", "../../../")]}})

    def test_ordered_marker_in_paragraph(self):
        for marker in ("2.", "10)", "0."):
            with self.subTest(marker=marker):
                entry = f"- prose\n  {marker} ~~~ " + B_STUB[2:]
                self.assertEqual(debt_split.split("### Build\n" + entry)[1],
                                 {"libSceB": {"Build": [entry.replace("../../", "../../../")]}})
        for prefix in ("- prose\n  1.", "- prose\n\n  2.", "- prose\n  1. first\n  2."):
            with self.subTest(prefix=prefix):
                self.assertEqual(debt_split.split("### Build\n" + prefix + " ~~~ " + B_STUB[2:])[1], {})

    def test_lazy_lines_keep_content_columns(self):
        for nested in ("  - detail\n  continued", "  - detail\n    - deeper\ncontinued"):
            with self.subTest(nested=nested):
                entry = f"{A_STUB}\n{nested}\n\n      See [guide](BUILD.md)"
                moved = entry.replace("../../", "../../../").replace("(BUILD.md)", "(../BUILD.md)")
                self.assertEqual(debt_split.split("### Build\n" + entry)[1], {"libSceA": {"Build": [moved]}})
        example = f"\ncontinued\n    - ~~~md\n      {B_STUB}\n      ~~~"
        entry = "-   " + A_STUB[2:]
        self.assertEqual(debt_split.split("### Build\n" + entry + example)[1],
                         {"libSceA": {"Build": [entry.replace("../../", "../../../") + example]}})

    def test_entry_fence_ends_before_the_next_section(self):
        for marker, indent in (("- ", "  "), ("-   ", "    ")):
            with self.subTest(marker=marker):
                example = marker + "```md\n" + indent + A_STUB + "\n" + indent + "```"
                text = f"### Build\n{example}\nA note\n### Runtime\n{B_STUB}\n"
                index, files, order = debt_split.split(text)
                self.assertIn(("entry", example), index)
                self.assertEqual(order, ["Build", "Runtime"])
                self.assertEqual(files, {"libSceB": {"Runtime": [B_STUB.replace("../../", "../../../")]}})

    def test_nested_fences_keep_sample_links_literal(self):
        for marker in ("- ", "1. "):
            with self.subTest(marker=marker):
                indent = " " * (2 + len(marker))
                example = f"  {marker}~~~md\n{indent}{B_STUB}\n{indent}~~~"
                entry = A_STUB + "\n" + example
                moved = A_STUB.replace("../../", "../../../") + "\n" + example
                self.assertEqual(debt_split.split("### Build\n" + entry)[1], {"libSceA": {"Build": [moved]}})

        example = "\n  -     " + B_STUB
        moved = A_STUB.replace("../../", "../../../") + example
        self.assertEqual(debt_split.split("### Build\n" + A_STUB + example)[1], {"libSceA": {"Build": [moved]}})

    def test_list_fence_preserves_following_headings(self):
        for marker in ("+ ", "* ", "1. "):
            with self.subTest(marker=marker):
                text = f"### Build\n{marker}~~~md\n   ### Example\n   ~~~\nA note\n### Later\n"
                self.assertEqual(debt_split.sections_of(text), ["Build", "Later"])

    def test_code_span_stops_at_a_paragraph_break(self):
        link = "[libSceB](../../core/libs/prx/libSceB/Export.cpp)"
        for blank in ("", "  ", "\t"):
            with self.subTest(blank=blank):
                entry = f"- Literal `\n{blank}\n  {link} and `"
                self.assertEqual(debt_split.split("### Build\n" + entry)[1],
                                 {"libSceB": {"Build": [entry.replace("../../", "../../../")]}})
        sample = f"- Example `\n  {link} and `"
        self.assertEqual(debt_split.split("### Build\n" + sample)[1], {})

    def test_wrapped_entry_ends_at_the_next_markdown_block(self):
        wrapped = "- The pending change affects\n" + A_STUB[2:] + "\nwhen the flag is set."
        cases = ((wrapped, " > A separate note"), (wrapped, "***"),
                 (wrapped, " ~~~md\n### Example\n" + B_STUB + "\n ~~~"),
                 (wrapped + "\n\n      example output", "A separate paragraph"))
        for entry, block in cases:
            with self.subTest(block=block):
                index, files, order = debt_split.split(f"### Build\n\n{entry}\n{block}\n")
                self.assertEqual(files, {"libSceA": {"Build": [entry.replace("../../", "../../../")]}})
                self.assertEqual(order, ["Build"])
                self.assertEqual(debt_split.render_index(index), f"### Build\n\n{block}\n")

    def test_thematic_break_does_not_turn_the_next_paragraph_into_an_entry(self):
        note = "- - -\n  " + A_STUB[2:]
        entry = "- - " + B_STUB
        index, files, _ = debt_split.split(f"### Build\n\n{note}\n\n{entry}\n")
        self.assertEqual(debt_split.render_index(index), f"### Build\n\n{note}\n")
        self.assertEqual(files, {"libSceB": {"Build": [entry.replace("../../", "../../../")]}})

    def test_loose_list_continuations_must_reach_the_item_text_column(self):
        for marker, indent, blank in (("- ", "  ", ""), ("-   ", "    ", " \t")):
            with self.subTest(marker=marker):
                entry = marker + A_STUB[2:] + f"\n{blank}\n{indent}Attached detail"
                paragraph = indent[1:] + "General note"
                text = f"### Build\n\n{entry}\n{blank}\n{paragraph}\n"
                index, files, _ = debt_split.split(text)
                self.assertEqual(debt_split.render_index(index), f"### Build\n\n{paragraph}\n")
                self.assertEqual(files, {"libSceA": {"Build": [entry.replace("../../", "../../../")]}})

    def test_moved_entry_relinks_indented_prose_but_keeps_example_links(self):
        example = "\n\n      " + B_STUB
        for prose in ("", "\n\n    " + C_STUB[2:]):
            with self.subTest(prose=prose):
                text = "### Build\n\n" + A_STUB + example + prose + "\n"
                moved = A_STUB.replace("../../", "../../../") + example + prose.replace("../../", "../../../")
                self.assertEqual(debt_split.split(text)[1], {"libSceA": {"Build": [moved]}})

    def test_code_indentation_is_relative_to_the_list_item(self):
        prose = "\n\n    " + C_STUB[2:]
        for example in ("-     " + B_STUB, "-   Example\n\n    ~~~md\n    " + B_STUB + "\n    ~~~"):
            with self.subTest(example=example):
                text = "### Build\n\n" + example + prose + "\n"
                moved = example + prose.replace("../../", "../../../")
                self.assertEqual(debt_split.split(text)[1], {"libSceC": {"Build": [moved]}})

    def test_only_links_outside_code_choose_the_destination(self):
        sample = "[example](../../core/libs/prx/libSceA/Example.cpp)"
        for code in (f"`{sample}`", f"\n\n  ~~~md\n  {sample}\n  ~~~", f"\n\n      {sample}"):
            with self.subTest(code=code):
                entry = "- Example: " + code
                index, files, _ = debt_split.split("### Build\n\n" + entry)
                self.assertEqual(index, [("heading", "### Build"), ("entry", entry)])
                self.assertEqual(files, {})
                text = "### Build\n\n" + entry + "\n\n  " + B_STUB[2:]
                moved = entry + "\n\n  " + B_STUB[2:].replace("../../", "../../../")
                self.assertEqual(debt_split.split(text)[1], {"libSceB": {"Build": [moved]}})

    def test_fenced_example_stays_intact_and_does_not_change_the_next_entry(self):
        for marker in ("````", "~~~~"):
            with self.subTest(marker=marker):
                example = f"{marker}markdown\n### Example\n\n\n{marker[:3]}\n{A_STUB}\n{marker}"
                text = f"### Build\n\n{example}\n\n{B_STUB}\n"
                index, files, order = debt_split.split(text)
                self.assertEqual(debt_split.render_index(index), f"### Build\n\n{example}\n")
                self.assertEqual(order, ["Build"])
                self.assertEqual(files, {"libSceB": {"Build": [B_STUB.replace("../../", "../../../")]}})

    def test_decorated_headings_group_entries_by_their_visible_title(self):
        first = "###  C# support\t###  "
        text = f"{first}\n\n{A_STUB}\n\n### C# support\n\n{A_FUNCTIONAL}\n"
        index, files, order = debt_split.split(text)
        self.assertEqual(debt_split.render_index(index), first + "\n\n### C# support\n")
        self.assertEqual(order, ["C# support", "C# support"])
        self.assertEqual(debt_split.render("# A", files["libSceA"], order),
                         "# A\n\n### C# support\n\n" + (A_STUB + "\n" + A_FUNCTIONAL).replace("../../", "../../../") + "\n")


class RenderTests(unittest.TestCase):
    def test_render_orders_sections_and_separates_entries(self):
        out = debt_split.render("# T", {"B": ["- b"], "A": ["- a"]}, ["A", "B"])
        self.assertEqual(out, "# T\n\n### A\n\n- a\n\n### B\n\n- b\n")


class ClosedPipeTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        subprocess.run(["git", "-C", str(self.root), "init", "-q", "-b", "main"], check=True, capture_output=True)
        index = self.root / INDEX
        index.parent.mkdir(parents=True, exist_ok=True)
        index.write_text(ORIGINAL, encoding="utf-8")

    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        read_fd, write_fd = os.pipe()
        os.close(read_fd)
        try:
            result = subprocess.run([sys.executable, str(TOOL), "split"], cwd=self.root,
                                    stdout=write_fd, stderr=subprocess.PIPE, timeout=20)
        finally:
            os.close(write_fd)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stderr, b"")

    def test_write_stdout_ignores_absent_stdout(self):
        original = debt_split.sys.stdout
        try:
            debt_split.sys.stdout = None
            debt_split.write_stdout("output")
        finally:
            debt_split.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = debt_split.sys.stdout
        try:
            broken = BrokenPipe()
            debt_split.sys.stdout = broken
            with patch.object(debt_split.os, "open", side_effect=OSError(24, "too many open files")):
                debt_split.write_stdout("output")
            self.assertIsNot(debt_split.sys.stdout, broken)
            debt_split.sys.stdout.flush()
        finally:
            debt_split.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = debt_split.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            debt_split.sys.stdout = broken
            with patch.object(debt_split.os, "open", return_value=devnull), \
                    patch.object(debt_split.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                debt_split.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(debt_split.sys.stdout, broken)
            debt_split.sys.stdout.flush()
        finally:
            debt_split.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
