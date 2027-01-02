import contextlib
import io
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path, PurePosixPath, PureWindowsPath
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import debt_fold
from check_conventions import Check

DEBT = "docs/dev/debt/libSceExample.md"
LINK = "../../../core/libs/prx/libSceExample/Export.cpp"
BASE = (f"# libSceExample technical debt\n\n### Silent stubs\n\n"
        f"- [sceExampleA]({LINK}) (libSceExample) - returns 0\n"
        f"- [sceExampleB]({LINK}) (libSceExample) - returns 0 without reading its argument\n\n"
        f"### Unknown function info\n\n"
        f"- [sceExampleC]({LINK}) (libSceExample) - unknown signature\n"
        f"- On Windows the [example worker]({LINK}) is not joined at exit\n")


BASE_TEXT = (f"# libSceExample technical debt\n\n### Silent stubs\n\n"
             f"- [sceExampleA]({LINK}) (libSceExample) - returns 0\n"
             f"- [sceExampleB]({LINK}) (libSceExample) - returns 0 without reading its argument\n")


class FoldTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.write(DEBT, BASE)

    def test_folding_blobs_matches_files(self):
        changes = "docs/dev/debt/changes/"
        blobs = {
            DEBT: BASE.replace("\n", "\r\n").encode(),
            changes + "b.md": b"# libSceExample\r## add Silent stubs\r- last\r",
            changes + "a.md": b"\xef\xbb\xbf# libSceExample\r\n## remove [sceExampleA]\r\n## add Silent stubs\r\n- first\r\n",
            changes + "nested/invalid.md": b"invalid",
            changes + "ignored.txt": b"invalid",
        }
        for name, data in blobs.items():
            (self.root / name).parent.mkdir(parents=True, exist_ok=True)
            (self.root / name).write_bytes(data)
        expected, _ = debt_fold.fold(self.root, write=False)
        self.assertIn("- first\n- last", expected["libSceExample"])
        self.assertNotIn("[sceExampleA]", expected["libSceExample"])
        self.assertEqual(debt_fold.fold_blobs(blobs), expected)

    def test_blob_order_matches_host_paths(self):
        changes = "docs/dev/debt/changes/"
        blobs = {
            DEBT: BASE.encode(),
            changes + "B.md": b"# libSceExample\n## add Silent stubs\n- upper\n",
            changes + "a.md": b"# libSceExample\n## add Silent stubs\n- lower\n",
        }
        for path, order in ((PureWindowsPath, "- lower\n- upper"), (PurePosixPath, "- upper\n- lower")):
            with self.subTest(path=path), patch.object(debt_fold, "Path", path):
                self.assertIn(order, debt_fold.fold_blobs(blobs)["libSceExample"])

    def test_blob_errors_match_files(self):
        name = "docs/dev/debt/changes/change.md"
        fragment = b"# libSceExample\r\n## remove [sceExampleB]\r\n"
        for debt, data in ((BASE.encode(), fragment + b"## remove reading its argument\n"),
                           (BASE.encode(), b"# libMissing\n"),
                           (b"line 1\r\nline 2\r\xff", fragment),
                           (BASE.encode(), fragment + b"\xff")):
            with self.subTest(data=data):
                (self.root / name).parent.mkdir(parents=True, exist_ok=True)
                (self.root / name).write_bytes(data)
                (self.root / DEBT).write_bytes(debt)
                with self.assertRaises(debt_fold.FoldError) as files:
                    debt_fold.fold(self.root, write=False)
                with self.assertRaises(debt_fold.FoldError) as blobs:
                    debt_fold.fold_blobs({DEBT: debt, name: data})
                self.assertEqual(str(blobs.exception), str(files.exception).replace(str(self.root / name), name))

    def test_missing_or_file_root_is_a_usage_error(self):
        not_a_directory = self.root / "not-a-directory"
        not_a_directory.write_text("file", encoding="utf-8")
        for root in (self.root / "missing", not_a_directory):
            with self.subTest(root=root.name):
                errors = io.StringIO()
                with contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as raised:
                    debt_fold.main(["--root", str(root), "--check"])
                self.assertEqual(raised.exception.code, 2)
                self.assertIn(str(root), errors.getvalue())
                self.assertIn("root must be an existing directory", errors.getvalue())
                self.assertNotIn("Traceback", errors.getvalue())

    def test_root_stat_error_is_a_usage_error(self):
        blocked = self.root / "blocked"
        errors = io.StringIO()
        with patch.object(debt_fold.Path, "is_dir", side_effect=OSError(36, "File name too long")), \
                contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as raised:
            debt_fold.main(["--root", str(blocked), "--check"])
        self.assertEqual(raised.exception.code, 2)
        self.assertIn(str(blocked), errors.getvalue())
        self.assertIn("File name too long", errors.getvalue())
        self.assertNotIn("Traceback", errors.getvalue())

    def test_unreadable_fragment_is_reported_cleanly_in_check_mode(self):
        name = "docs/dev/debt/changes/invalid-encoding.md"
        self.write(name, "")
        fragment = self.root / name
        fragment.write_bytes(b"\xff")
        original = (self.root / DEBT).read_bytes()
        errors = io.StringIO()
        with contextlib.redirect_stderr(errors):
            status = debt_fold.main(["--root", str(self.root), "--check"])
        self.assertEqual(status, 1)
        self.assertIn(str(fragment), errors.getvalue())
        self.assertIn("utf-8", errors.getvalue())
        self.assertEqual((self.root / DEBT).read_bytes(), original)
        self.assertTrue(fragment.is_file())

    def test_non_utf8_debt_file_is_reported_cleanly_in_check_mode(self):
        self.fragment("a", f"# libSceExample\n\n## add Silent stubs\n\n- [sceExampleD]({LINK}) (libSceExample) - returns 0\n")
        path = self.root / DEBT
        path.write_bytes(path.read_bytes() + b"\xff")
        errors = io.StringIO()
        with contextlib.redirect_stderr(errors):
            status = debt_fold.main(["--root", str(self.root), "--check"])
        self.assertEqual(status, 1)
        self.assertIn(f"{DEBT}:{BASE.count(chr(10)) + 1}:", errors.getvalue())
        self.assertNotIn(str(self.root), errors.getvalue())
        self.assertIn("utf-8", errors.getvalue())
        self.assertNotIn("Traceback", errors.getvalue())

    def test_non_utf8_debt_file_is_reported_cleanly_in_show_mode(self):
        path = self.root / DEBT
        path.write_bytes(path.read_bytes() + b"\xff")
        errors = io.StringIO()
        with contextlib.redirect_stderr(errors):
            status = debt_fold.main(["--root", str(self.root), "--show", "libSceExample"])
        self.assertEqual(status, 1)
        self.assertIn(f"{DEBT}:{BASE.count(chr(10)) + 1}:", errors.getvalue())
        self.assertNotIn(str(self.root), errors.getvalue())
        self.assertIn("utf-8", errors.getvalue())
        self.assertNotIn("Traceback", errors.getvalue())

    def test_decode_line_counts_crlf_and_bare_cr_line_endings(self):
        path = self.root / DEBT
        for content, line in ((b"a\rb\r\xff", 3), (b"a\r\nb\xff", 2), (b"a\nb\xff", 2)):
            with self.subTest(content=content):
                path.write_bytes(content)
                errors = io.StringIO()
                with contextlib.redirect_stderr(errors):
                    status = debt_fold.main(["--root", str(self.root), "--show", "libSceExample"])
                self.assertEqual(status, 1)
                self.assertIn(f"{DEBT}:{line}:", errors.getvalue())
                self.assertNotIn(str(self.root), errors.getvalue())

    def test_fold_reports_decode_and_other_applicability_problems_together(self):
        (self.root / "docs/dev/debt/libc.md").write_bytes(b"# libc technical debt\n\n\xff\n")
        self.fragment("a", "# libc\n\n## add Silent stubs\n\n- [sceNew](link) (libc) - new\n")
        self.fragment("b", "# libSceExample\n\n## remove ZZZ_NOT_THERE\n")
        code, _, error = self.run_fold("--check")
        self.assertEqual(code, 1)
        self.assertIn("docs/dev/debt/libc.md:3:", error)
        self.assertIn("docs/dev/debt/changes/b.md:", error)

    def write(self, name, text):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def fragment(self, name, text):
        self.write(f"docs/dev/debt/changes/{name}.md", text)

    def debt(self):
        return (self.root / DEBT).read_text(encoding="utf-8")

    def run_fold(self, *args):
        stdout, stderr = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            code = debt_fold.main(["--root", str(self.root), *args])
        return code, stdout.getvalue(), stderr.getvalue()

    def test_two_fragments_add_to_one_section(self):
        self.fragment("a", f"# libSceExample\n\n## add Silent stubs\n\n- [sceExampleD]({LINK}) (libSceExample) - returns 0\n")
        self.fragment("b", f"# libSceExample\n\n## add Silent stubs\n\n- [sceExampleE]({LINK}) (libSceExample) - returns 1\n")
        self.assertEqual(self.run_fold()[0], 0)
        lines = self.debt().split("\n")
        self.assertEqual(lines[5:8], [f"- [sceExampleB]({LINK}) (libSceExample) - returns 0 without reading its argument",
                                      f"- [sceExampleD]({LINK}) (libSceExample) - returns 0",
                                      f"- [sceExampleE]({LINK}) (libSceExample) - returns 1"])
        self.assertEqual(list((self.root / "docs/dev/debt/changes").glob("*.md")), [])

    def test_add_follows_the_last_entry_that_links_the_same_file(self):
        inventory = "../../../core/libs/prx/libSceExample/InventoryExports.cpp"
        self.write(DEBT, f"# libSceExample technical debt\n\n### Unknown function info\n\n- [sceExampleC]({LINK}) (libSceExample) - unknown signature\n"
                         f"- [`sceExamplePending`]({inventory}) - NID `abc`\n")
        self.fragment("a", f"# libSceExample\n\n## add Unknown function info\n\n- [sceExampleG]({LINK}) (libSceExample) - unknown signature\n")
        self.run_fold()
        self.assertEqual(self.debt().split("\n")[4:7], [f"- [sceExampleC]({LINK}) (libSceExample) - unknown signature",
                                                        f"- [sceExampleG]({LINK}) (libSceExample) - unknown signature",
                                                        f"- [`sceExamplePending`]({inventory}) - NID `abc`"])


    def test_multi_add_keeps_each_entry_with_its_target_file(self):
        link_a = "../../../core/libs/prx/libSceExample/A.cpp"
        link_b = "../../../core/libs/prx/libSceExample/B.cpp"
        self.write(DEBT, f"# libSceExample technical debt\n\n### Unknown function info\n\n"
                         f"- [sceExampleA]({link_a}) (libSceExample) - existing A\n"
                         f"- [sceExampleB]({link_b}) (libSceExample) - existing B\n")
        self.fragment("a", f"# libSceExample\n\n## add Unknown function info\n\n"
                            f"- [sceExampleA2]({link_a}) (libSceExample) - new A2\n"
                            f"- [sceExampleB2]({link_b}) (libSceExample) - new B2\n"
                            f"- [sceExampleA3]({link_a}) (libSceExample) - new A3\n"
                            "  with a continuation\n")
        self.assertEqual(self.run_fold()[0], 0)
        entries = [line for line in self.debt().splitlines() if line.startswith("- ")]
        self.assertEqual(entries, [f"- [sceExampleA]({link_a}) (libSceExample) - existing A",
                                   f"- [sceExampleA2]({link_a}) (libSceExample) - new A2",
                                   f"- [sceExampleA3]({link_a}) (libSceExample) - new A3",
                                   f"- [sceExampleB]({link_b}) (libSceExample) - existing B",
                                   f"- [sceExampleB2]({link_b}) (libSceExample) - new B2"])
        self.assertIn("  with a continuation", self.debt())

    def test_add_keeps_the_blank_line_between_entries_of_a_spaced_file(self):
        self.write(DEBT, f"# libSceExample technical debt\n\n### Silent stubs\n\n- [sceExampleA]({LINK}) (libSceExample) - returns 0\n\n"
                         f"### Unknown function info\n\n- [sceExampleC]({LINK}) (libSceExample) - unknown signature\n")
        self.fragment("a", f"# libSceExample\n\n## add Silent stubs\n\n- [sceExampleD]({LINK}) (libSceExample) - returns 0\n"
                           f"- [sceExampleE]({LINK}) (libSceExample) - returns 1\n")
        self.assertEqual(self.run_fold()[0], 0)
        self.assertEqual(self.debt().split("\n")[4:11], [f"- [sceExampleA]({LINK}) (libSceExample) - returns 0", "",
                                                         f"- [sceExampleD]({LINK}) (libSceExample) - returns 0", "",
                                                         f"- [sceExampleE]({LINK}) (libSceExample) - returns 1", "",
                                                         "### Unknown function info"])

    def test_show_writes_a_debt_file_outside_the_ansi_code_page_as_utf8(self):
        self.write(DEBT, BASE.replace("returns 0 without reading its argument", "returns ∞"))
        stdout = io.TextIOWrapper(io.BytesIO(), encoding="cp1252")
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(io.StringIO()):
            code = debt_fold.main(["--root", str(self.root), "--show", "libSceExample"])
            stdout.flush()
        self.assertEqual(code, 0)
        self.assertIn("returns ∞", stdout.buffer.getvalue().decode("utf-8"))

    def test_add_creates_a_missing_section(self):
        self.fragment("a", f"# libSceExample\n\n## add Pending exports\n\n- [sceExampleF]({LINK}) (libSceExample) - throws\n")
        self.run_fold()
        self.assertTrue(self.debt().endswith(f"### Pending exports\n\n- [sceExampleF]({LINK}) (libSceExample) - throws\n"))

    def test_a_fragment_saved_with_a_byte_order_mark_folds_without_it(self):
        path = self.root / "docs/dev/debt/changes/a.md"
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(f"﻿# libSceExample\r\n\r\n## add Silent stubs\r\n\r\n- [sceExampleD]({LINK}) (libSceExample) - returns 0\r\n".encode("utf-8"))
        self.assertEqual(self.run_fold("--check")[0], 0)
        self.assertEqual(self.run_fold()[0], 0)
        self.assertIn(f"- [sceExampleD]({LINK}) (libSceExample) - returns 0\n", self.debt())
        self.assertNotIn("﻿", self.debt())

    def test_change_and_remove_by_a_unique_piece_of_text(self):
        self.fragment("a", f"# libSceExample\n\n## change [sceExampleA]\n\n- [sceExampleA]({LINK}) (libSceExample) - clears the pool, as the 4.03 module does\n\n"
                           "## remove On Windows the [example worker]\n")
        self.assertEqual(self.run_fold()[0], 0)
        text = self.debt()
        self.assertIn("clears the pool, as the 4.03 module does", text)
        self.assertNotIn("example worker", text)
        self.assertIn(f"- [sceExampleC]({LINK}) (libSceExample) - unknown signature\n", text)

    def test_refuses_a_target_that_is_not_one_entry(self):
        self.fragment("a", "# libSceExample\n\n## remove returns 0\n")
        code, _, error = self.run_fold()
        self.assertEqual(code, 1)
        self.assertIn("'returns 0' matches 2 entries of libSceExample, not one", error)
        self.assertEqual(self.debt(), BASE)

    def test_refuses_two_fragments_on_one_entry(self):
        self.fragment("a", f"# libSceExample\n\n## change [sceExampleC]\n\n- [sceExampleC]({LINK}) (libSceExample) - takes a handle\n")
        self.fragment("b", "# libSceExample\n\n## remove [sceExampleC]\n")
        code, _, error = self.run_fold()
        self.assertEqual(code, 1)
        self.assertIn("changes/b.md:3 and docs/dev/debt/changes/a.md:3 both target the same libSceExample entry", error)
        self.assertEqual(self.debt(), BASE)

    def test_refuses_an_unknown_library(self):
        self.fragment("a", "# libSceMissing\n\n## remove [sceExampleC]\n")
        code, _, error = self.run_fold()
        self.assertEqual(code, 1)
        self.assertIn("no debt file for libSceMissing", error)

    def test_refuses_an_operation_before_the_library_line(self):
        entry = f"- [sceExampleD]({LINK}) (libSceExample) - returns 0\n"
        self.fragment("a", f"## add Silent stubs\n\n{entry}")
        code, _, error = self.run_fold()
        self.assertEqual(code, 1)
        self.assertIn("changes/a.md:1: operation before a '# <library>' line", error)
        self.assertEqual(self.debt(), BASE)

    def test_refuses_a_heading_that_is_neither_a_library_nor_an_operation(self):
        self.fragment("a", "# libSceExample\n\n## note\n\n- one entry\n")
        code, _, error = self.run_fold()
        self.assertEqual(code, 1)
        self.assertIn("changes/a.md:3: expected '# <library>' or '## add|change|remove ...'", error)
        self.assertEqual(self.debt(), BASE)

    def test_refuses_text_outside_an_operation(self):
        self.fragment("a", "# libSceExample\n\nstray text\n")
        code, _, error = self.run_fold()
        self.assertEqual(code, 1)
        self.assertIn("changes/a.md:3: text outside an operation", error)
        self.assertEqual(self.debt(), BASE)

    def test_refuses_the_wrong_number_of_entries_per_operation(self):
        entry = f"- [sceExampleD]({LINK}) (libSceExample) - returns 0\n"
        cases = [
            ("## add Silent stubs\n", "'add' takes one or more entries"),
            (f"## change [sceExampleA]\n\n{entry}{entry}", "'change' takes one entry"),
            (f"## remove [sceExampleA]\n\n{entry}", "'remove' takes no entry"),
        ]
        for operation, expected in cases:
            with self.subTest(operation=operation.splitlines()[0]):
                self.fragment("a", f"# libSceExample\n\n{operation}")
                code, _, error = self.run_fold()
                self.assertEqual(code, 1)
                self.assertIn("changes/a.md:3: ", error)
                self.assertIn(expected, error)
                self.assertEqual(self.debt(), BASE)

    def test_refuses_the_same_entry_twice_in_one_fragment(self):
        changed = f"- [sceExampleA]({LINK}) (libSceExample) - returns 0, as the module does\n"
        self.fragment("a", f"# libSceExample\n\n## change [sceExampleA]\n\n{changed}\n"
                           f"## change [sceExampleA]\n\n{changed}")
        code, _, error = self.run_fold()
        self.assertEqual(code, 1)
        self.assertIn("changes/a.md:3 and docs/dev/debt/changes/a.md:7 both target the same libSceExample entry", error)
        self.assertIn("name each entry once per fragment", error)
        self.assertEqual(self.debt(), BASE)

    def test_add_creates_a_section_after_a_file_without_a_trailing_newline(self):
        self.write(DEBT, BASE.rstrip("\n"))
        entry = f"- [sceExampleF]({LINK}) (libSceExample) - throws\n"
        self.fragment("a", f"# libSceExample\n\n## add Pending exports\n\n{entry}")
        self.assertEqual(self.run_fold()[0], 0)
        self.assertEqual(self.debt(), BASE + f"\n### Pending exports\n\n{entry}")

    def test_add_keeps_an_entry_with_a_continuation_line(self):
        entry = (f"- [sceExampleD]({LINK}) (libSceExample) - returns 0\n"
                 "  because the module does\n")
        later = f"- [sceExampleE]({LINK}) (libSceExample) - returns 1\n"
        self.fragment("a", f"# libSceExample\n\n## add Silent stubs\n\n{entry}\n"
                           f"## add Silent stubs\n\n{later}")
        self.assertEqual(self.run_fold()[0], 0)
        lines = self.debt().split("\n")
        added = lines.index(f"- [sceExampleD]({LINK}) (libSceExample) - returns 0")
        self.assertEqual(lines[added + 1], "  because the module does")
        self.assertEqual(lines[added + 2], later.rstrip("\n"))

    def test_change_replaces_an_entry_with_a_continuation_line(self):
        replacement = (f"- [sceExampleB]({LINK}) (libSceExample) - clears the pool\n"
                       "  and returns the previous owner\n")
        later = f"- [sceExampleF]({LINK}) (libSceExample) - throws\n"
        self.fragment("a", f"# libSceExample\n\n## change [sceExampleB]\n\n{replacement}\n"
                           f"## add Silent stubs\n\n{later}")
        self.assertEqual(self.run_fold()[0], 0)
        lines = self.debt().split("\n")
        changed = lines.index(f"- [sceExampleB]({LINK}) (libSceExample) - clears the pool")
        self.assertEqual(lines[changed + 1], "  and returns the previous owner")
        self.assertEqual(lines[changed + 2], later.rstrip("\n"))

    def test_check_and_show_leave_the_files(self):
        self.fragment("a", "# libSceExample\n\n## remove [sceExampleB]\n")
        self.assertEqual(self.run_fold("--check")[0], 0)
        code, shown, _ = self.run_fold("--show", "libSceExample")
        self.assertEqual(code, 0)
        self.assertNotIn("sceExampleB", shown)
        self.assertEqual(self.debt(), BASE)
        self.assertTrue((self.root / "docs/dev/debt/changes/a.md").is_file())

    def test_folds_index_and_dotted_hyphen_and_underscore_libraries(self):
        index = (
            "# Project technical debt\n\n### Functional\n\n"
            "- [generalItem](core/example.cpp) - original gap\n"
        )
        dotted = (
            "# libSceAjm.native technical debt\n\n### Silent stubs\n\n"
            "- [sceAjmA](../../../core/libs/prx/libSceAjm.native/Export.cpp) (libSceAjm.native) - returns 0\n"
        )
        multi_dot = (
            "# libReactNative.Modules.Vsh.WebAppLauncher technical debt\n\n### Silent stubs\n\n"
            "- [rnA](../../../core/libs/prx/libReactNative.Modules.Vsh.WebAppLauncher/Export.cpp) "
            "(libReactNative.Modules.Vsh.WebAppLauncher) - returns 0\n"
        )
        hyphen = (
            "# libSceFont-module technical debt\n\n### Silent stubs\n\n"
            "- [sceFontA](../../../core/libs/prx/libSceFont-module/Export.cpp) (libSceFont-module) - returns 0\n"
        )
        underscore = (
            "# libkernel_sys technical debt\n\n### Silent stubs\n\n"
            "- [sceKernelA](../../../core/libs/prx/libkernel_sys/Export.cpp) (libkernel_sys) - returns 0\n"
        )
        self.write("docs/dev/TechnicalDebt.md", index)
        self.write("docs/dev/debt/libSceAjm.native.md", dotted)
        self.write("docs/dev/debt/libReactNative.Modules.Vsh.WebAppLauncher.md", multi_dot)
        self.write("docs/dev/debt/libSceFont-module.md", hyphen)
        self.write("docs/dev/debt/libkernel_sys.md", underscore)
        self.fragment(
            "valid",
            "# TechnicalDebt\n\n## change [generalItem]\n\n- [generalItem](core/example.cpp) - updated gap\n\n"
            "# libSceAjm.native\n\n## add Silent stubs\n\n"
            "- [sceAjmB](../../../core/libs/prx/libSceAjm.native/Export.cpp) (libSceAjm.native) - returns 1\n\n"
            "# libReactNative.Modules.Vsh.WebAppLauncher\n\n## remove [rnA]\n\n"
            "# libSceFont-module\n\n## add Silent stubs\n\n"
            "- [sceFontB](../../../core/libs/prx/libSceFont-module/Export.cpp) (libSceFont-module) - returns 1\n\n"
            "# libkernel_sys\n\n## add Silent stubs\n\n"
            "- [sceKernelB](../../../core/libs/prx/libkernel_sys/Export.cpp) (libkernel_sys) - returns 1\n",
        )
        code, shown_index, error = self.run_fold("--show", "TechnicalDebt")
        self.assertEqual(code, 0, error)
        self.assertIn("updated gap", shown_index)
        code, shown_multi, error = self.run_fold("--show", "libReactNative.Modules.Vsh.WebAppLauncher")
        self.assertEqual(code, 0, error)
        self.assertNotIn("rnA", shown_multi)
        self.assertEqual((self.root / "docs/dev/TechnicalDebt.md").read_text(encoding="utf-8"), index)
        self.assertEqual(self.run_fold()[0], 0)
        self.assertIn("updated gap", (self.root / "docs/dev/TechnicalDebt.md").read_text(encoding="utf-8"))
        self.assertIn("sceAjmB", (self.root / "docs/dev/debt/libSceAjm.native.md").read_text(encoding="utf-8"))
        self.assertNotIn("rnA", (self.root / "docs/dev/debt/libReactNative.Modules.Vsh.WebAppLauncher.md").read_text(encoding="utf-8"))
        self.assertIn("sceFontB", (self.root / "docs/dev/debt/libSceFont-module.md").read_text(encoding="utf-8"))
        self.assertIn("sceKernelB", (self.root / "docs/dev/debt/libkernel_sys.md").read_text(encoding="utf-8"))

    def test_refuses_traversal_outside_debt_dir_and_leaves_victim_untouched(self):
        readme = "# Example\n\n### Notes\n\n- [victim](core/example.cpp) - original\n"
        sub = "# Sub\n\n### Notes\n\n- [subVictim](core/example.cpp) - original\n"
        dot = "# Dot\n\n### Notes\n\n- [dotVictim](core/example.cpp) - original\n"
        victims = {
            "README.md": readme,
            "docs/dev/debt/sub/target.md": sub,
            "docs/dev/debt/.md": dot,
            "docs/dev/debt/..md": dot,
            "docs/dev/debt/...md": dot,
        }
        cases = [
            ("../../../README", "victim"),
            ("..\\..\\..\\README", "victim"),
            ("sub/target", "subVictim"),
            ("sub\\target", "subVictim"),
            ("", "dotVictim"),
            (".", "dotVictim"),
            ("..", "dotVictim"),
        ]
        for target_name, entry in cases:
            with self.subTest(target=target_name):
                for rel_path, content in victims.items():
                    self.write(rel_path, content)
                fragment_path = self.root / "docs/dev/debt/changes/escape.md"
                fragment_text = (
                    f"# {target_name}\n\n## change {entry}\n\n"
                    f"- [{entry}](core/example.cpp) - hijacked\n"
                )
                self.fragment("escape", fragment_text)
                with self.assertRaises(debt_fold.FoldError):
                    debt_fold.fold(self.root, write=True)
                code, stdout, stderr = self.run_fold()
                self.assertEqual(code, 1)
                self.assertEqual(stdout, "")
                self.assertIn("invalid library", stderr)
                self.assertTrue(fragment_path.is_file())
                self.assertEqual(fragment_path.read_text(encoding="utf-8"), fragment_text)
                self.assertEqual(self.debt(), BASE)
                for rel_path, content in victims.items():
                    self.assertEqual((self.root / rel_path).read_text(encoding="utf-8"), content)
                fragment_path.unlink()

    def test_refuses_cross_platform_malformed_library_names(self):
        readme = "# Example\n\n### Notes\n\n- [victim](core/example.cpp) - original\n"
        self.write("README.md", readme)
        malformed = [
            "../../../README",
            "../README",
            "a/b",
            "./libSceExample",
            "..\\..\\..\\README",
            "..\\README",
            "a\\b",
            ".\\libSceExample",
            "/etc/passwd",
            "/README",
            "\\Windows\\win.ini",
            "\\README",
            "//server/share/README",
            "\\\\server\\share\\README",
            "C:README",
            "C:/README",
            "C:\\README",
            "C:",
            "libSceExample:stream",
            "README:$DATA",
            ":stream",
            "",
            ".",
            "..",
            "...",
            ".hidden",
            "libSceExample.",
            "lib\x00SceExample",
            "lib\nSceExample",
            "lib\rSceExample",
            "lib\tSceExample",
            "lib\x1fSceExample",
            "lib\x7fSceExample",
        ]
        for bad in malformed:
            with self.subTest(library=bad):
                with self.assertRaises(debt_fold.FoldError) as ctx:
                    debt_fold.debt_file(bad)
                self.assertIn("invalid library", str(ctx.exception))
                if "\n" not in bad and "\r" not in bad:
                    fragment_text = f"# {bad}\n\n## remove [sceExampleA]\n"
                    self.fragment("bad", fragment_text)
                    code, stdout, stderr = self.run_fold()
                    self.assertEqual(code, 1)
                    self.assertEqual(stdout, "")
                    self.assertIn("docs/dev/debt/changes/bad.md:1:", stderr)
                    self.assertIn("invalid library", stderr)
                    self.assertEqual(self.debt(), BASE)
                    self.assertEqual((self.root / "README.md").read_text(encoding="utf-8"), readme)
                    self.assertTrue((self.root / "docs/dev/debt/changes/bad.md").is_file())
                    (self.root / "docs/dev/debt/changes/bad.md").unlink()

    def test_refuses_invalid_show_targets_without_traceback_or_mutation(self):
        readme = "# Example\n\n- [victim](core/example.cpp) - secret\n"
        self.write("README.md", readme)
        self.write("docs/dev/debt/sub/target.md", "# Sub\n")
        self.write("docs/dev/debt/.md", "# Empty\n")
        self.write("docs/dev/debt/..md", "# Dot\n")
        self.write("docs/dev/debt/...md", "# DotDot\n")
        pending = f"# libSceExample\n\n## add Silent stubs\n\n- [sceExampleD]({LINK}) (libSceExample) - returns 0\n"
        self.fragment("pending", pending)
        bad_targets = [
            "../../../README",
            "..\\..\\..\\README",
            "sub/target",
            "sub\\target",
            "/README",
            "\\README",
            "//server/share/README",
            "\\\\server\\share\\README",
            "C:README",
            "C:\\README",
            "libSceExample:stream",
            "README:$DATA",
            "",
            ".",
            "..",
            "lib\x00SceExample",
            "lib\nSceExample",
            "lib\tSceExample",
            "lib\x7fSceExample",
        ]
        for bad in bad_targets:
            with self.subTest(show=bad):
                code, stdout, stderr = self.run_fold("--show", bad)
                self.assertEqual(code, 1)
                self.assertEqual(stdout, "")
                self.assertIn("invalid library", stderr)
                self.assertNotIn("Traceback", stderr)
                self.assertNotIn("no debt file", stderr)
                self.assertEqual(self.debt(), BASE)
                self.assertEqual((self.root / "README.md").read_text(encoding="utf-8"), readme)
                self.assertEqual((self.root / "docs/dev/debt/changes/pending.md").read_text(encoding="utf-8"), pending)
        code, stdout, stderr = self.run_fold("--show", "libSceMissing")
        self.assertEqual(code, 1)
        self.assertEqual(stdout, "")
        self.assertIn("no debt file for libSceMissing", stderr)

    def test_refuses_mixed_valid_and_malformed_fragments_atomically(self):
        readme = "# Example\n\n### Notes\n\n- [victim](core/example.cpp) - original\n"
        index = "# Project technical debt\n\n### Functional\n\n- [generalItem](core/example.cpp) - original\n"
        self.write("README.md", readme)
        self.write("docs/dev/TechnicalDebt.md", index)
        valid_frag = (
            f"# libSceExample\n\n## change [sceExampleA]\n\n"
            f"- [sceExampleA]({LINK}) (libSceExample) - updated\n\n"
            f"# TechnicalDebt\n\n## change [generalItem]\n\n"
            f"- [generalItem](core/example.cpp) - updated\n"
        )
        malformed_frag = "# ../../../README\n\n## change victim\n\n- [victim](core/example.cpp) - hijacked\n"
        self.fragment("a", valid_frag)
        self.fragment("b", malformed_frag)
        code, _, stderr = self.run_fold()
        self.assertEqual(code, 1)
        self.assertIn("invalid library", stderr)
        self.assertEqual(self.debt(), BASE)
        self.assertEqual((self.root / "README.md").read_text(encoding="utf-8"), readme)
        self.assertEqual((self.root / "docs/dev/TechnicalDebt.md").read_text(encoding="utf-8"), index)
        self.assertEqual((self.root / "docs/dev/debt/changes/a.md").read_text(encoding="utf-8"), valid_frag)
        self.assertEqual((self.root / "docs/dev/debt/changes/b.md").read_text(encoding="utf-8"), malformed_frag)
        (self.root / "docs/dev/debt/changes/a.md").unlink()
        (self.root / "docs/dev/debt/changes/b.md").unlink()
        mixed_frag = f"{valid_frag}\n{malformed_frag}"
        self.fragment("mixed", mixed_frag)
        code, _, stderr = self.run_fold()
        self.assertEqual(code, 1)
        self.assertIn("invalid library", stderr)
        self.assertEqual(self.debt(), BASE)
        self.assertEqual((self.root / "README.md").read_text(encoding="utf-8"), readme)
        self.assertEqual((self.root / "docs/dev/TechnicalDebt.md").read_text(encoding="utf-8"), index)
        self.assertEqual((self.root / "docs/dev/debt/changes/mixed.md").read_text(encoding="utf-8"), mixed_frag)


class OutputTests(unittest.TestCase):
    def test_show_into_a_closed_pipe_exits_cleanly_without_traceback(self):
        import os
        import subprocess
        # A temporary root, so pending fragments in the real checkout cannot change the exit code.
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "docs/dev/debt/changes").mkdir(parents=True)
            line = f"- [sceExampleA]({LINK}) (libc) - returns 0\n"
            (root / "docs/dev/debt/libc.md").write_text("# libc technical debt\n\n### Silent stubs\n\n" + line * 4096, encoding="utf-8")
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            try:
                process = subprocess.Popen(
                    [sys.executable, str(Path(debt_fold.__file__).resolve()), "--root", str(root), "--show", "libc"],
                    stdout=write_fd,
                    stderr=subprocess.PIPE,
                )
            finally:
                os.close(write_fd)
            try:
                _, stderr_bytes = process.communicate(timeout=60)
            except subprocess.TimeoutExpired:
                process.kill()
                _, stderr_bytes = process.communicate()
                raise
            stderr = stderr_bytes.decode("utf-8", errors="replace")
            self.assertEqual(process.returncode, 0, stderr)
            self.assertEqual(stderr, "")


class SpaceTests(unittest.TestCase):
    def test_space_adds_blank_before_entries_after_text(self):
        import debt_fold
        self.assertEqual(debt_fold.space(["- a", "- b"]), ["- a", "", "- b"])
        self.assertEqual(debt_fold.space(["text", "- a"]), ["text", "", "- a"])
        self.assertEqual(debt_fold.space(["- a", "", "- b"]), ["- a", "", "- b"])


class SpacedTests(unittest.TestCase):
    def test_spaced_is_false_when_two_entries_touch(self):
        import debt_fold
        apart = [(0, 1, "- a"), (2, 3, "- b")]
        touching = [(0, 1, "- a"), (1, 2, "- b")]
        self.assertTrue(debt_fold.spaced(apart))
        self.assertFalse(debt_fold.spaced(touching))
class TargetTests(unittest.TestCase):
    def test_target_is_none_without_a_target_marker(self):
        import debt_fold
        self.assertIsNone(debt_fold.target("- plain entry with no target"))


class ParseFragmentTests(unittest.TestCase):
    def test_parse_refuses_a_library_with_no_debt_file(self):
        import debt_fold
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            fragment = root / "fragment.md"
            fragment.write_text("# libMissing\n", encoding="utf-8")
            with self.assertRaisesRegex(debt_fold.FoldError, "no debt file for libMissing"):
                debt_fold.parse(fragment, root)

class UnitsTests(unittest.TestCase):
    def test_units_keeps_data_rows_and_skips_header_and_separator(self):
        text = "| Name | Value |\n| --- | --- |\n| x | y |\n"
        self.assertEqual(debt_fold.units(text), {3: "| x | y |"})

    def test_units_lists_bullet_entries_by_their_line(self):
        found = debt_fold.units(BASE_TEXT)
        self.assertEqual(sorted(found), [5, 6])
        self.assertTrue(found[5].startswith(f"- [sceExampleA]({LINK})"))



class FindTests(unittest.TestCase):
    def operation(self, target):
        return debt_fold.Operation("fragment.md", 9, "libSceExample", "change", target, "")

    def test_find_returns_the_span_of_the_one_matching_entry(self):
        self.assertEqual(debt_fold.find(debt_fold.spans(BASE_TEXT)[0], self.operation("sceExampleA")), (4, 5))

    def test_find_refuses_a_target_matching_several_entries(self):
        with self.assertRaisesRegex(debt_fold.FoldError, "matches 2 entries"):
            debt_fold.find(debt_fold.spans(BASE_TEXT)[0], self.operation("sceExample"))

    def test_find_refuses_a_target_matching_no_entry(self):
        with self.assertRaisesRegex(debt_fold.FoldError, "matches 0 entries"):
            debt_fold.find(debt_fold.spans(BASE_TEXT)[0], self.operation("sceMissing"))


class StaleTests(unittest.TestCase):
    FRAGMENT = "docs/dev/debt/changes/a.md"

    def setUp(self):
        directory = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name) / "repo"
        self.root.mkdir()
        self.git("init", "-q", "-b", "main")
        self.git("config", "core.autocrlf", "false")
        self.commit(DEBT, BASE)
        self.commit(self.FRAGMENT, f"# libSceExample\n\n## change [sceExampleA]\n\n- [sceExampleA]({LINK}) (libSceExample) - returns 0, measured\n")

    def git(self, *args, cwd=None):
        return subprocess.run(["git", "-c", "user.name=Test", "-c", "user.email=test@example.com", "-c", "commit.gpgsign=false", *args],
                              cwd=cwd or self.root, capture_output=True, check=True, encoding="utf-8").stdout.strip()

    def commit(self, name, text):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(text.encode("utf-8"))
        self.git("add", ".")
        self.git("commit", "-qm", f"docs: change {name}")

    def change_entry(self, name="sceExampleA"):
        self.commit(DEBT, (self.root / DEBT).read_text(encoding="utf-8").replace(f"[{name}]({LINK}) (libSceExample) - ", f"[{name}]({LINK}) (libSceExample) - now "))

    def change_fragment(self):
        self.commit(self.FRAGMENT, (self.root / self.FRAGMENT).read_text(encoding="utf-8").replace("measured", "now measured"))

    def run_fold(self, *args, root=None):
        stdout, stderr = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            code = debt_fold.main(["--root", str(root or self.root), *args])
        self.assertEqual((code, stdout.getvalue()), (0, ""))
        return stderr.getvalue()

    def test_warns_when_the_branch_changes_an_entry_a_pending_fragment_replaces(self):
        self.git("checkout", "-qb", "branch")
        self.change_entry()
        for args in (("--check", "--base", "main"), ("--stale",)):
            with self.subTest(args=args):
                error = self.run_fold(*args)
                self.assertIn(f"{self.FRAGMENT}:3: warning: the entry in {DEBT} changed in {self.git('rev-parse', 'HEAD')[:12]}", error)
                self.assertEqual(error.count("warning"), 1)

    def test_conventions_check_reports_the_same_warning(self):
        self.git("checkout", "-qb", "branch")
        self.change_entry()
        previous = Path.cwd()
        try:
            os.chdir(self.root)
            check = Check("main", "HEAD")
            check.debt_fragments()
        finally:
            os.chdir(previous)
        self.assertEqual([finding[:3] for finding in check.findings], [("debt-stale", self.FRAGMENT, 3)])

    def test_changing_the_fragment_afterwards_clears_the_warning(self):
        self.change_entry()
        self.assertIn("warning", self.run_fold("--stale"))
        self.change_fragment()
        self.assertEqual(self.run_fold("--stale"), "")

    def test_a_branch_that_changes_both_is_not_warned_in_either_order(self):
        self.git("checkout", "-qb", "branch")
        self.change_fragment()
        self.change_entry()
        self.assertEqual(self.run_fold("--check", "--base", "main"), "")

    def test_warns_when_the_base_changed_the_entry_while_the_branch_changed_the_fragment(self):
        self.git("checkout", "-qb", "branch")
        self.change_fragment()
        self.git("checkout", "-q", "main")
        self.change_entry()
        self.git("checkout", "-q", "branch")
        self.assertIn(f"{self.FRAGMENT}:3: warning", self.run_fold("--check", "--base", "main"))

    def test_names_the_line_of_the_branch_when_the_base_inserted_lines_above(self):
        self.git("checkout", "-qb", "branch")
        self.change_entry()
        self.git("checkout", "-q", "main")
        text = (self.root / self.FRAGMENT).read_text(encoding="utf-8")
        self.commit(self.FRAGMENT, text.replace("\n", "\n\n\n", 1))
        self.git("checkout", "-q", "branch")
        self.assertIn(f"{self.FRAGMENT}:3: warning", self.run_fold("--check", "--base", "main"))

    def test_check_leaves_out_entries_the_branch_does_not_concern(self):
        self.change_entry()
        self.git("checkout", "-qb", "branch")
        self.change_entry("sceExampleB")
        self.assertEqual(self.run_fold("--check", "--base", "main"), "")
        self.assertIn("warning", self.run_fold("--stale"))

    def test_changing_another_operation_of_the_fragment_keeps_the_warning(self):
        self.commit(self.FRAGMENT, (self.root / self.FRAGMENT).read_text(encoding="utf-8") + "\n## remove [sceExampleB]\n")
        self.git("checkout", "-qb", "branch")
        self.change_entry()
        self.commit(self.FRAGMENT, (self.root / self.FRAGMENT).read_text(encoding="utf-8").replace("## remove [sceExampleB]", "## remove [sceExampleB]("))
        for args in (("--check", "--base", "main"), ("--stale",)):
            with self.subTest(args=args):
                error = self.run_fold(*args)
                self.assertIn(f"{self.FRAGMENT}:3: warning", error)
                self.assertEqual(error.count("warning"), 1)

    def test_a_correction_in_a_merge_commit_clears_the_warning(self):
        self.git("checkout", "-qb", "branch", "HEAD")
        self.commit("other.md", "other\n")
        self.git("checkout", "-q", "main")
        self.change_entry()
        self.git("merge", "-q", "--no-ff", "--no-commit", "branch")
        self.change_fragment()
        self.assertEqual(self.git("rev-list", "--count", "--merges", "HEAD"), "1")
        self.assertEqual(self.run_fold("--stale"), "")
        correction = self.git("rev-parse", "HEAD")
        self.change_entry()
        self.assertIn(f"after this fragment ({correction[:12]})", self.run_fold("--stale"))

    def test_reads_a_remove_operation_followed_by_a_line_of_spaces(self):
        self.commit(self.FRAGMENT, "# libSceExample\n\n## remove [sceExampleA]\n \n")
        self.change_entry()
        error = self.run_fold("--stale")
        self.assertIn(f"{self.FRAGMENT}:3: warning", error)
        self.assertIn("folding deletes the newer text", error)

    def test_finds_a_fragment_whose_name_git_quotes(self):
        name = 'docs/dev/debt/changes/a"b.md'
        self.git("-c", "core.protectNTFS=false", "update-index", "--add", "--cacheinfo", f"100644,{self.git('rev-parse', f'HEAD:{self.FRAGMENT}')},{name}")
        self.git("commit", "-qm", "docs: add a fragment")
        (self.root / DEBT).write_bytes((self.root / DEBT).read_bytes().replace(b"(libSceExample) - ", b"(libSceExample) - now "))
        self.git("add", DEBT)
        self.git("commit", "-qm", "docs: change the entry")
        self.assertIn(name, [finding[0].fragment for finding in debt_fold.stale(self.root)])

    def test_reads_sha256_commit_names(self):
        repository = self.root.parent / "sha256"
        repository.mkdir()
        self.git("init", "-q", "-b", "main", "--object-format=sha256", cwd=repository)
        self.git("config", "core.autocrlf", "false", cwd=repository)
        fragment = (self.root / self.FRAGMENT).read_text(encoding="utf-8")
        self.root = repository
        self.commit(DEBT, BASE)
        self.commit(self.FRAGMENT, fragment)
        self.change_entry()
        self.assertIn(f"{self.FRAGMENT}:3: warning", self.run_fold("--stale"))

    def test_says_so_and_passes_when_an_object_is_missing(self):
        name = self.git("rev-parse", f"HEAD:{DEBT}")
        run = debt_fold._git
        with patch.object(debt_fold, "_git", lambda root, *args, data=None: run(root, *args, data=data and data.replace(name.encode(), b"0" * 40))):
            self.assertIn("did not check for stale fragments: git cat-file: no object", self.run_fold("--stale"))

    def test_says_so_and_passes_without_git(self):
        with patch("subprocess.run", side_effect=FileNotFoundError(2, "No such file or directory")):
            self.assertIn("did not check for stale fragments", self.run_fold("--check"))
            self.assertIn("did not check for stale fragments", self.run_fold("--stale"))

    def test_says_so_and_passes_without_enough_history(self):
        self.change_entry()
        shallow = self.root.parent / "shallow"
        self.git("clone", "-q", "--depth", "1", self.root.as_uri(), str(shallow))
        self.assertIn("did not check for stale fragments: the clone is shallow", self.run_fold("--stale", root=shallow))
        self.git("checkout", "-qb", "branch", "HEAD~1")
        self.commit(DEBT, BASE.replace("returns 0\n", "returns 1\n"))
        self.assertIn("does not merge cleanly", self.run_fold("--check", "--base", "main"))
        (self.root / ".git").rename(self.root / "moved")
        with patch.dict(os.environ, {"GIT_CEILING_DIRECTORIES": str(self.root.parent)}):
            self.assertIn("did not check for stale fragments", self.run_fold("--check"))


if __name__ == "__main__":
    unittest.main()
