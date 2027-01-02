import subprocess
import os
import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import debt_fold
import debt_report

DEBT = "docs/dev/debt/libSceExample.md"
LINK = "../../../core/libs/prx/libSceExample/Export.cpp"
GONE = "../../../core/libs/prx/libSceExample/Gone.cpp"


def write(root, files):
    for name, text in files.items():
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")


class EntryTests(unittest.TestCase):
    def test_entries_keep_their_section_and_skip_prose(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write(root, {
                "docs/dev/TechnicalDebt.md": "# Project technical debt\n\nProse, not an entry.\n",
                DEBT: f"# libSceExample technical debt\n\n### Silent stubs\n\n- [sceA]({LINK}) - returns 0\n\n### Functional\n\n- [sceB]({LINK}) - partial\n  - a sub-item\n",
            })
            found = debt_report.entries(root)
        self.assertEqual([(e.file, e.line, e.section) for e in found], [(DEBT, 5, "Silent stubs"), (DEBT, 9, "Functional")])
        self.assertIn("a sub-item", found[1].text)

    def test_report_applies_pending_fragments(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write(root, {
                "docs/dev/TechnicalDebt.md": "# Project technical debt\n",
                "docs/dev/debt/libc.md": "# libc technical debt\n\n### Silent stubs\n\n- [sceOld](../../../core/libs/prx/libc/Export.cpp) (libc) - old\n",
                "docs/dev/debt/changes/my-branch.md": "# libc\n\n## add Silent stubs\n\n- [sceNew](../../../core/libs/prx/libc/Export.cpp) (libc) - new\n\n## remove [sceOld]\n",
            })
            names = [name for row in debt_report.report(root) for name in row["names"]]
        self.assertIn("sceNew", names)
        self.assertNotIn("sceOld", names)

    def test_names_come_from_link_subjects_and_lowercase_ticked_identifiers(self):
        text = f"- [sceA, sceB and `sceC`]({LINK}) - `fchmodat` returns `ENOSPC` on `std::string`"
        self.assertEqual(debt_report.subjects(text), ["sceA", "sceB", "sceC"])
        self.assertEqual(debt_report.entry_names(text), ["sceA", "sceB", "sceC", "fchmodat"])
        self.assertEqual(debt_report.entry_names(f"- [Nine unnamed exports]({LINK}) - return 0"), [])

    def test_names_come_from_descriptive_link_labels_when_exported(self):
        exported = {"sceA", "sceB", "FT_Open", "Width", "encode_all"}
        cases = {
            "sceA guest output": ["sceA"],
            "sceA / sceB": ["sceA", "sceB"],
            "sceA, sceUnlisted, and sceB": ["sceA", "sceUnlisted", "sceB"],
            "Read-only bitmaps in `FT_Open_nid_postfix`": ["FT_Open_nid_postfix"],
            "sceUnlisted guest output": [],
            "Width of drawn lines": [],
            "Coder::encode_all and encode_all::Tag members": [],
        }
        for label, expected in cases.items():
            with self.subTest(label=label):
                self.assertEqual(debt_report.entry_names(f"- [{label}]({LINK}) - partial", exported), expected)

    def test_subjects_without_a_link_are_empty(self):
        self.assertEqual(debt_report.subjects("sceA has no link"), [])
        self.assertEqual(debt_report.entry_names("sceA has no link"), [])

    def test_generic_words_are_not_names(self):
        text = f"- [libSceExample]({LINK}) - parameterless `int` declarations through `_nid_postfix`, see `sceD`"
        self.assertEqual(debt_report.entry_names(text), ["sceD"])


class SourceTests(unittest.TestCase):
    ENTRY = "- [sceExample](../../../core/example.cpp) - work left\n"
    ROW = "| `sceExample` | `abcdefghijk` |\n"
    CHANGES = "docs/dev/debt/changes/"

    def sources(self, debt, **fragments):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write(root, {DEBT: debt, **{f"{self.CHANGES}{name}.md": f"# libSceExample\n\n{text}" for name, text in fragments.items()}})
            found = debt_report.entries(root)
            folded, _ = debt_fold.fold(root, write=False)
            lines = folded.get("libSceExample", debt).split("\n")
            for entry in found:
                name, number = entry.source.rsplit(":", 1)
                first = entry.text.split("\n")[0]
                self.assertEqual(lines[entry.line - 1], first)
                self.assertEqual((root / name).read_text(encoding="utf-8").split("\n")[int(number) - 1], first)
        return [(entry.line, entry.section, entry.source) for entry in found]

    def test_added_entry_with_the_text_of_a_later_entry(self):
        debt = f"# libSceExample\n\n### Functional\n\n- unrelated\n\n### Other\n\n{self.ENTRY}"
        self.assertEqual(self.sources(debt, a=f"## add Functional\n\n{self.ENTRY}"), [
            (5, "Functional", f"{DEBT}:5"),
            (7, "Functional", f"{self.CHANGES}a.md:5"),
            (11, "Other", f"{DEBT}:9"),
        ])

    def test_changed_entry_with_the_text_of_a_later_entry(self):
        debt = f"### Functional\n\n- unrelated\n\n### Other\n\n{self.ENTRY}"
        self.assertEqual(self.sources(debt, a=f"## change unrelated\n\n{self.ENTRY}"), [
            (3, "Functional", f"{self.CHANGES}a.md:5"),
            (7, "Other", f"{DEBT}:7"),
        ])

    def test_removed_entry_added_again_elsewhere(self):
        debt = f"### Functional\n\n{self.ENTRY}\n### Other\n\n- unrelated\n"
        self.assertEqual(self.sources(debt, a=f"## remove [sceExample]\n\n## add Other\n\n{self.ENTRY}"), [
            (5, "Other", f"{DEBT}:7"),
            (7, "Other", f"{self.CHANGES}a.md:7"),
        ])

    def test_one_of_two_entries_with_the_same_first_line_is_removed(self):
        debt = f"### Functional\n\n{self.ENTRY}  first detail\n\n{self.ENTRY}  second detail\n"
        self.assertEqual(self.sources(debt, a="## remove first detail\n"), [(3, "Functional", f"{DEBT}:6")])

    def test_several_fragments_add_the_same_text(self):
        debt = f"### Functional\n\n- unrelated\n\n### Other\n\n{self.ENTRY}"
        self.assertEqual(self.sources(debt, a=f"## add Other\n\n{self.ENTRY}", b=f"## add Functional\n\n{self.ENTRY}\n{self.ENTRY}",
                                      c=f"## add New\n\n{self.ENTRY}"), [
            (3, "Functional", f"{DEBT}:3"),
            (5, "Functional", f"{self.CHANGES}b.md:5"),
            (7, "Functional", f"{self.CHANGES}b.md:7"),
            (11, "Other", f"{DEBT}:7"),
            (13, "Other", f"{self.CHANGES}a.md:5"),
            (17, "New", f"{self.CHANGES}c.md:5"),
        ])

    def test_lines_past_65536_in_debt_files_and_fragments(self):
        gap = "\n" * 65536
        self.assertEqual(self.sources(f"{gap}- existing\n"), [(65537, None, f"{DEBT}:65537")])
        debt = f"### Functional\n\n- unrelated\n{gap}### Other\n\n{self.ENTRY}"
        self.assertEqual(self.sources(debt, a=f"## add Functional\n{gap}{self.ENTRY}"), [
            (3, "Functional", f"{DEBT}:3"),
            (5, "Functional", f"{self.CHANGES}a.md:65540"),
            (65544, "Other", f"{DEBT}:65542"),
        ])

    def test_operations_match_only_text_that_is_in_the_file(self):
        for target in ("\U000F0000", "\U00100003", "libSceExample.md:3"):
            with self.subTest(target=target), self.assertRaisesRegex(ValueError, "matches 0 entries"):
                self.sources(f"### Other\n\n{self.ENTRY}", a=f"## remove {target}\n")

    def test_table_rows_named_in_full_and_repeated(self):
        header = "| Name | NID |\n| --- | --- |\n"
        debt = f"### Functional\n\n{header}| `sceOld` | `1234567890A` |\n\n### Other\n\n{header}{self.ROW}"
        self.assertEqual(self.sources(debt, a=f"## change | `sceOld` | `1234567890A` |\n\n{self.ROW}", b=f"## add Functional\n\n{self.ROW}"), [
            (5, "Functional", f"{self.CHANGES}a.md:5"),
            (6, "Functional", f"{self.CHANGES}b.md:5"),
            (12, "Other", f"{DEBT}:11"),
        ])


class LabelTests(unittest.TestCase):
    def test_closer(self):
        cases = {
            "read from the firmware 13.42 disassembly, not measured on a console": "console",
            "unverified on a PS5. `(uint16_t mss)` follows Vita3K": "console",
            "the console's answer for an unwritable output is not known": "console",
            "the native behavior have not been measured": "console",
            "on firmware 13.42 both return 0x802A00FF, measured in an emulator": "console",
            "unknown signature (NID GKMjPmDls-w)": "firmware",
            "signature and behavior are unverified, so this parameterless declaration is for import resolution only": "firmware",
            "no credible prototype was found; it is declared without parameters": "firmware",
            "the argument lists need the firmware module": "firmware",
            "fails on RADV before RDNA2": "gpu",
            "not measured on other drivers, and lavapipe hangs": "gpu",
            "works. Closes when: PPSA01234 reaches its menu": "title",
            "no game title has been verified with it": "title",
            "PPSA01234 calls it with a null pointer": "code",
            "throws for a reason that no longer holds": "code",
            "unmeasured. Closes when: a test pins the order": "code",
            "as a payload process on a PS5 (firmware 13.60) answered them; the host send is unbounded": "code",
            "a dispatch takes 13 ms on an RTX 4090": "code",
            "No title use of the fix is established": "code",
        }
        for text, expected in cases.items():
            with self.subTest(text=text):
                self.assertEqual(debt_report.closer(f"- [sceA]({LINK}) - {text}"), expected)

    def test_closer_tells_finished_console_measurements_from_missing_ones(self):
        cases = {
            "measured on a PS5 (firmware 13): a null handle returns 0. The host keeps no such state": "code",
            "follows the sizes measured on a console": "code",
            "measured on a PS5: a null handle returns 0; what an open handle answers is unknown": "console",
            "measured on a PS5: the third argument carries an unknown layout": "console",
            "measured on a PS5 (one run; a title process may differ)": "console",
            "none of it is measured on a console": "console",
            "only the unmap case was measured on a console": "console",
            "neither the limit nor the error is measured on a PS5": "console",
            "measured on RDNA2, not on the console": "console",
            "a host fallback, not a console measurement": "console",
            "the order is not console-measured": "console",
            "throws until measured on a PS5": "console",
            "a guess. Closes when: measured on a PS5": "console",
            "a guess. Closes when measured on a PS5": "console",
        }
        for text, expected in cases.items():
            with self.subTest(text=text):
                self.assertEqual(debt_report.closer(f"- [sceA]({LINK}) - {text}"), expected)

    def test_closer_recognizes_required_console_checks(self):
        cases = {
            "Closes when: compared on a PS5.": "console",
            "Closes when: verified on a PS5.": "console",
            "Closes when: compared with a retail PS5.": "console",
            "Closes when: the layout is checked against a PS5.": "console",
            "Closes when: the exports are compared with the console.": "console",
            "Closes when: compared with a console module and the stubs are replaced.": "console",
            "Closes when: the result is compared with the console in a title process.": "console",
            "Closes when: the objects have been compared with the console.": "console",
            "verified on a PS5. Closes when: the host path is tested.": "code",
            "compared with a retail PS5.": "code",
            "Closes when: checked on Linux against the saved console output.": "code",
            "Closes when: the host output is compared with the console output saved in the fixture.": "code",
            "Closes when: the host implementation reproduces the results already verified on a PS5.": "code",
            "Closes when: the host matches a value previously checked on the console.": "code",
            "Closes when: the host matches results that have already been verified on a PS5.": "code",
            "Closes when: a value already verified on a PS5 is implemented and tested on a console.": "console",
            "Closes when: the signature is unknown and the layout is checked on a PS5.": "firmware",
            "Closes when: tested on other GPUs and verified on a console.": "gpu",
        }
        for text, expected in cases.items():
            with self.subTest(text=text):
                self.assertEqual(debt_report.closer(text), expected)

    def test_labels_distinguish_completed_reference_checks_from_required_checks(self):
        cases = {
            "the host implementation reproduces the existing results that have been verified on a PS5.": "code",
            "the host implementation reproduces the existing results that have already been verified on a PS5.": "code",
            "the host matches results that have been verified on a PS5.": "code",
            "the host matches results that have already been verified on a PS5.": "code",
            "the host matches a value that has been checked against the console.": "code",
            "the host reproduces saved outputs which have been confirmed with a retail PS5.": "code",
            "the host matches results that were verified on a PS5.": "code",
            "the host matches results that have been verified on a PS5 and the host tests pass.": "code",
            "the existing results have been verified on a PS5.": "console",
            "new results that have been verified on a PS5.": "console",
            "the result has been checked against the console.": "console",
            "the host matches results that have not been verified on a PS5.": "console",
            "the host matches results that have been verified on a PS5 and the new output is checked on a console.": "console",
            "the host matches results that have been verified on a PS5 and tested on a console.": "console",
            "the host matches results that have been verified on a PS5 but timing is unverified on a console.": "console",
        }
        cases.update({
            f"{subject} {verb} results that have {already}been verified on a PS5.": expected
            for subject, expected in (
                ("a console test", "console"),
                ("the PS5", "console"),
                ("a console test of the host implementation", "console"),
                ("the host implementation", "code"),
                ("the host path", "code"),
                ("a host test", "code"),
            )
            for verb in ("matches", "reproduces")
            for already in (("", "already ") if expected == "code" else ("",))
        })
        for text, expected in cases.items():
            with self.subTest(text=text):
                self.assertEqual(debt_report.closer(f"Closes when: {text}"), expected)
                self.assertEqual(debt_report._entry_labels(f"Closes when: {text}", Path("."), set()), ([expected], None))

    def test_closer_reads_past_periods_inside_a_sentence(self):
        cases = {
            "measured with the [hardware oracle](../HW_ORACLE.md) on RDNA2, not on the console's gfx1013": "console",
            "the parameter list of `libSceExample.sprx` 13.42 is unknown": "firmware",
            "the parameter list in libSceExample.sprx is known, but behavior is unknown on a console": "console",
            "the parameter lists are verified and timing is unverified on a PS5": "console",
            "parameter lists, return types and behavior remain unverified": "firmware",
            "the parameter list is documented but unverified on a PS5": "firmware",
            "the parameter list is documented but remains unverified on a PS5": "firmware",
            "the parameter lists are known, but are still unverified on a PS5": "firmware",
            "the parameter list is documented but behavior remains unverified on a PS5": "console",
            "the console's answer in libSceExample.sprx 13.42 is unknown": "console",
            "the console's answer is 0. An unknown flag throws": "code",
            "the console's answer is 0.\nAn unknown flag throws": "code",
        }
        for text, expected in cases.items():
            with self.subTest(text=text):
                self.assertEqual(debt_report.closer(f"- [sceA]({LINK}) - {text}"), expected)

    def test_closer_finds_unverified_console_behaviour(self):
        cases = {
            "not compared with a console module": "console",
            "read from disassembly and not run on a console: a null handle returns 0": "console",
            "have not been verified against a running PS5 module": "console",
            "is unverified against the PS5 module": "console",
            "console fault behavior for invalid guest pointers is unverified": "console",
            "what a console returns for another title's saves is not known": "console",
            "follows upstream, without console verification": "console",
            "the console signature and behavior remain unverified": "firmware",
            "signatures, parameter layouts and behaviour are unknown": "firmware",
            "the signatures themselves are unverified on a PS5": "firmware",
            "the signature of sceFoo is unverified on a PS5": "firmware",
            "the prototype for `sceFoo` remains unknown": "firmware",
            "the console signature, `FT_Open_Args` layout and errors are unverified": "firmware",
            "the signature of sceFoo is known, but behavior is unknown on a console": "console",
            "the signature is known, but behavior is unknown on a console": "console",
            "the prototype and errors are known and timing is unverified on a console": "console",
            "the console returns 0; macOS is untested": "code",
            "the console returns 0: the host path is untested": "code",
            "the console returns 0, but the host path is untested": "code",
            "measured on PS5, whereas Windows is unverified": "code",
            "the PS5 returns 0 while Linux remains unchecked": "code",
            "the console returns 0, but its timing remains unknown": "console",
            "the host works, but the console result is unknown": "console",
            "the console returns 0, but macOS has not been compared against a PS5": "console",
            "is not run when the handle is closed": "code",
        }
        for text, expected in cases.items():
            with self.subTest(text=text):
                self.assertEqual(debt_report.closer(f"- [sceA]({LINK}) - {text}"), expected)

    def test_platforms(self):
        self.assertEqual(debt_report.platforms("on Windows and macOS"), ["windows", "macos"])
        self.assertEqual(debt_report.platforms("on Windows, macOS and Linux"), [])
        self.assertEqual(debt_report.platforms("on a windows host"), [])

    def test_test_words_read_only_test_sources(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write(root, {
                "core/libs/prx/libSceExample/tests/Example.cpp": "int main() { return sceA(); }\n",
                "core/libs/tests/test_example.py": "NAME = 'fchmodat'\n",
                "core/libs/tests/GuestSched.cpp": "int main() { return sched_rr_get_interval_nid_postfix(0, nullptr) + sceC_nid_no_patch(); }\n",
                "core/libs/prx/libSceExample/Export.cpp": "int sceB() { return 0; }\n",
            })
            words = debt_report.test_words(root)
        self.assertTrue({"sceA", "fchmodat", "sched_rr_get_interval", "sceC"} <= words)
        self.assertNotIn("sceB", words)

    def test_untested(self):
        words = {"sceA"}
        self.assertFalse(debt_report.untested(f"- [sceA, sceB]({LINK}) - x", words))
        self.assertTrue(debt_report.untested(f"- [sceB]({LINK}) - x", words))
        self.assertIsNone(debt_report.untested(f"- [Nine unnamed exports]({LINK}) - x", words))

    def test_plain_words_count_only_when_exported(self):
        words = {"start", "writes", "fchmodat"}
        text = f"- [writes]({LINK}) - `start` and `size`"
        self.assertIsNone(debt_report.untested(text, words))
        self.assertFalse(debt_report.untested(text, words, {"start"}))
        self.assertTrue(debt_report.untested(f"- [fchmodat]({LINK}) - x", set(), {"fchmodat"}))
        self.assertTrue(debt_report.untested(f"- [sceA]({LINK}) - x", {"start"}))

    def test_exported_names_skip_tests(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write(root, {
                "core/libs/prx/libSceExample/Export.cpp": "int APS5_VABI sceA(int a) { return a; }\nextern \"C\" int fchmodat_nid_postfix(int a) { return a; }\n",
                "core/libs/prx/libSceExample/tests/Example.cpp": "int APS5_VABI sceTestOnly() { return 0; }\n",
            })
            self.assertEqual(debt_report.exported_names(root), {"sceA", "fchmodat"})

    def test_helper_names_in_entries_match_test_words(self):
        for suffix in ("_nid_postfix", "_nid_no_patch", "_nid_no_patch_cut"):
            with self.subTest(suffix=suffix):
                text = f"- [sceA{suffix}]({LINK}) - partial"
                self.assertFalse(debt_report.untested(text, {"sceA"}))
                self.assertTrue(debt_report.untested(text, set()))

    def test_plain_helper_exports_keep_their_base_names(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write(root, {
                "core/libs/prx/libSceExample/Export.cpp": (
                    "int APS5_VABI fchmodat_nid_no_patch(int a) { return a; }\n"
                    "int APS5_VABI fchownat_nid_no_patch_cut(int a) { return a; }\n"
                    "int APS5_VABI fstatat_nid_postfix(int a) { return a; }\n"
                ),
            })
            exported = debt_report.exported_names(root)
        self.assertEqual(exported, {"fchmodat", "fchownat", "fstatat"})
        for name in exported:
            with self.subTest(name=name):
                self.assertTrue(debt_report.untested(f"- [{name}]({LINK}) - partial", set(), exported))
                self.assertFalse(debt_report.untested(f"- [{name}]({LINK}) - partial", {name}, exported))

    def test_stale_is_a_link_to_a_file_that_is_gone(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write(root, {"core/libs/prx/libSceExample/Export.cpp": "int APS5_VABI sceA() { return 0; }\n"})
            self.assertEqual(debt_report.stale(f"- [sceA]({GONE}) - throws", root), "missing link core/libs/prx/libSceExample/Gone.cpp")
            self.assertIsNone(debt_report.stale(f"- [sceA]({LINK}) - throws", root))

    def test_stale_without_a_link_is_none(self):
        with tempfile.TemporaryDirectory() as directory:
            self.assertIsNone(debt_report.stale("sceA has no link", Path(directory)))

    def test_test_words_reads_a_non_ascii_test_source(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write(root, {"core/libs/tests/GuestUnicode.cpp": "// \u00e9t\u00e9\nint main() { return testMarker(); }\n"})
            self.assertIn("testMarker", debt_report.test_words(root))

    def test_test_words_keep_a_name_with_an_unknown_nid_suffix(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write(root, {"core/libs/tests/GuestSched.cpp": "int main() { return sceFoo_nid_other(); }\n"})
            words = debt_report.test_words(root)
        self.assertIn("sceFoo_nid_other", words)

    def test_exported_names_reads_a_non_ascii_source(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write(root, {"core/libs/prx/libSceExample/Export.cpp": (
                "// \u00e9\n"
                "int APS5_VABI sceUnicode() { return 0; }\n"
                "int fchownat_nid_postfix() { return 0; }\n"
            )})
            self.assertEqual(debt_report.exported_names(root), {"sceUnicode", "fchownat"})


class ReportTests(unittest.TestCase):
    FILES = {
        "docs/dev/TechnicalDebt.md": "# Project technical debt\n",
        DEBT: (
            "# libSceExample technical debt\n\n### Unknown function info\n\n"
            f"- [sceQuiet]({LINK}) - throws until measured on a PS5, on Windows\n"
            f"- [sceLoud]({LINK}) - layout unknown. Labels: firmware, tested, linux\n"
            f"- [sceGone]({GONE}) - layout unknown\n"
        ),
        "core/libs/prx/libSceExample/Export.cpp": "int APS5_VABI sceQuiet() { return 0; }\n",
        "core/libs/prx/libSceExample/tests/Example.cpp": "int main() { return sceLoud(0); }\n",
    }

    def run_main(self, argv):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write(root, self.FILES)
            output = io.StringIO()
            with mock.patch.object(debt_report, "ROOT", root), contextlib.redirect_stdout(output):
                code = debt_report.main(argv)
            return code, output.getvalue()

    def test_report_includes_folded_table_entries(self):
        files = dict(self.FILES)
        files[DEBT] = (
            "### Functional\n\n- `sceQuiet` is partial\n  on Windows\n\n"
            "| Name | NID |\n| --- | --- |\n"
            "| `sceOld` | `abcdefghijk` |\n| `sceRemoved` | `+234567890A` |\n"
            "| `sceLoud` | `abc123def45` |\n"
            "| `PartyNetworkGetNetworkDescriptor` | `5xYxiOtOccA` |\n"
            "| `libExampleQuery` | `abc123def46` |\n"
            "| `Unknown` | `abc123def47` |\n\n"
            "### Missing data exports\n\n| Name | NID | Bytes |\n| :--- | :---: | ---: |\n"
            "| `example_class` | `1234567890A` | 72 |\n\n"
            "| Call | Titles importing it |\n| --- | --- |\n| `sceOther` | 3 |\n"
        )
        files["docs/dev/debt/changes/update.md"] = (
            "# libSceExample\n\n## change sceOld\n\n| `sceNew` | `abcdefghijk` |\n\n## remove sceRemoved\n"
        )
        with mock.patch.object(self, "FILES", files):
            code, output = self.run_main(["libSceExample", "--json"])
            self.assertEqual(code, 0)
            self.assertEqual([(r["line"], r["section"], r["names"]) for r in json.loads(output)], [
                (3, "Functional", ["sceQuiet"]),
                (8, "Functional", ["sceNew"]),
                (9, "Functional", ["sceLoud"]),
                (10, "Functional", ["PartyNetworkGetNetworkDescriptor"]),
                (11, "Functional", ["libExampleQuery"]),
                (12, "Functional", []),
                (18, "Missing data exports", ["example_class"]),
            ])
            code, output = self.run_main(["--label", "no-test"])
            self.assertEqual(code, 0)
            self.assertIn(f"{DEBT}:8: sceNew: code, no-test", output)
            self.assertNotIn("sceLoud", output)
            self.assertIn(f"{DEBT}:10: PartyNetworkGetNetworkDescriptor: code, no-test", output)
            self.assertNotIn(f"{DEBT}:12:", output)
            self.assertIn("5 entries: 5 code, 5 no-test, 1 windows", output)

    def test_json_labels_and_override(self):
        code, output = self.run_main(["--json"])
        rows = json.loads(output)
        self.assertEqual(code, 0)
        self.assertEqual([(r["line"], r["labels"], r["reason"]) for r in rows], [
            (5, ["console", "no-test", "windows"], None),
            (6, ["firmware", "linux"], None),
            (7, ["code", "no-test", "stale?"], "missing link core/libs/prx/libSceExample/Gone.cpp"),
        ])

    def test_text_report_uses_utf8_with_an_ascii_console(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            files = dict(self.FILES)
            files[DEBT] = "# Debt\n\n### Functional\n\n- [sceGone](../../../core/libs/gone-é.cpp) - unknown\n"
            write(root, files)
            command = ("import sys; sys.path.insert(0, sys.argv[1]); import debt_report; "
                       "from pathlib import Path; debt_report.ROOT = Path(sys.argv[2]); "
                       "sys.exit(debt_report.main([]))")
            result = subprocess.run([sys.executable, "-c", command, str(Path(debt_report.__file__).parent), str(root)],
                                    capture_output=True, env={**os.environ, "PYTHONIOENCODING": "ascii:strict"}, timeout=10)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("gone-é.cpp", result.stdout.decode("utf-8"))

    def test_rows_locate_entries_in_the_file_that_holds_them(self):
        files = dict(self.FILES)
        files["docs/dev/TechnicalDebt.md"] = "# Project technical debt\n\n### Build\n\n- slow build\n"
        files[DEBT] = (
            "# libSceExample technical debt\n\n### Functional\n\n"
            f"- [sceGone]({LINK}) - dropped\n\n- [sceOld]({LINK}) - old\n\n- [sceKept]({LINK}) - kept\n\n- [sceKept]({LINK}) - kept\n"
        )
        files["docs/dev/debt/changes/a.md"] = (
            f"\ufeff# libSceExample\n\n## remove [sceGone]\n\n## change [sceOld]\n\n\n- [sceOld]({LINK}) - new\n  in two lines\n\n"
            f"## add Functional\n\n- [sceFirst]({LINK}) - first\n- [sceSecond]({LINK}) - second\n"
        )
        files["docs/dev/debt/changes/b.md"] = "# TechnicalDebt\n\n## add Build\n\n- slower build\n"
        with mock.patch.object(self, "FILES", files):
            code, output = self.run_main(["--json"])
            self.assertEqual(code, 0)
            rows = json.loads(output)
            self.assertEqual([(row["names"], row["source"]) for row in rows], [
                ([], "docs/dev/TechnicalDebt.md:5"),
                ([], "docs/dev/debt/changes/b.md:5"),
                (["sceOld"], "docs/dev/debt/changes/a.md:8"),
                (["sceKept"], f"{DEBT}:9"),
                (["sceKept"], f"{DEBT}:11"),
                (["sceFirst"], "docs/dev/debt/changes/a.md:13"),
                (["sceSecond"], "docs/dev/debt/changes/a.md:14"),
            ])
            code, output = self.run_main(["TechnicalDebt"])
        self.assertEqual(code, 0)
        self.assertEqual(output, (
            "docs/dev/TechnicalDebt.md:5: -: code\n"
            "docs/dev/TechnicalDebt.md:7: -: code [docs/dev/debt/changes/b.md:5]\n"
            "2 entries: 2 code\n"
        ))

    def test_text_filter_and_counts(self):
        code, output = self.run_main(["libSceExample", "--label", "no-test"])
        self.assertEqual(code, 0)
        self.assertIn(f"{DEBT}:5: sceQuiet: console, no-test, windows", output)
        self.assertIn(f"{DEBT}:7: sceGone: code, no-test, stale? (missing link core/libs/prx/libSceExample/Gone.cpp)", output)
        self.assertNotIn(f"{DEBT}:6:", output)
        self.assertIn("2 entries: 2 no-test, 1 console, 1 windows, 1 code, 1 stale?", output)

    def test_json_helper_named_entry_is_tested(self):
        files = dict(self.FILES)
        files[DEBT] = f"# libSceExample technical debt\n\n### Functional\n\n- [sceQuiet_nid_no_patch]({LINK}) - partial\n"
        files["core/libs/prx/libSceExample/tests/Example.cpp"] = "int main() { return sceQuiet_nid_no_patch(); }\n"
        with mock.patch.object(self, "FILES", files):
            code, output = self.run_main(["--json"])
        self.assertEqual(code, 0)
        self.assertEqual(json.loads(output)[0]["labels"], ["code"])

    def test_descriptive_link_labels_are_named_and_matched_to_tests(self):
        files = dict(self.FILES)
        files[DEBT] = f"### Functional\n\n- [sceQuiet guest output]({LINK}) - partial\n- [sceLoud / sceQuiet]({LINK}) - partial\n"
        files["core/libs/prx/libSceExample/Export.cpp"] = "int APS5_VABI sceQuiet() { return 0; }\nint APS5_VABI sceLoud() { return 0; }\n"
        with mock.patch.object(self, "FILES", files):
            code, output = self.run_main([])
        self.assertEqual(code, 0)
        self.assertIn(f"{DEBT}:3: sceQuiet: code, no-test\n", output)
        self.assertIn(f"{DEBT}:4: sceLoud, sceQuiet: code\n", output)

    def test_invalid_utf8_debt_document_gets_a_path_qualified_error(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write(root, self.FILES)
            source = root / DEBT
            source.write_bytes(b"# invalid \xff")
            with mock.patch.object(debt_report, "ROOT", root), contextlib.redirect_stderr(io.StringIO()) as errors:
                with self.assertRaises(SystemExit) as failure:
                    debt_report.main(["--json"])
            self.assertEqual(failure.exception.code, 2)
            self.assertIn(str(source), errors.getvalue())

    def test_invalid_utf8_debt_document_targeted_by_a_fragment_gets_a_path_qualified_error(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write(root, {**self.FILES, "docs/dev/debt/changes/my-branch.md": "# libc\n\n## add Silent stubs\n\n- [sceNew](../../../core/libs/prx/libc/Export.cpp) (libc) - new\n"})
            source = root / "docs/dev/debt/libc.md"
            source.write_bytes(b"# libc technical debt \xff\n")
            with mock.patch.object(debt_report, "ROOT", root), contextlib.redirect_stderr(io.StringIO()) as errors:
                with self.assertRaises(SystemExit) as failure:
                    debt_report.main(["--json"])
            self.assertEqual(failure.exception.code, 2)
            self.assertIn(str(source), errors.getvalue())
            self.assertNotIn("Traceback", errors.getvalue())

    def test_invalid_utf8_pending_fragment_gets_a_path_qualified_error(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write(root, self.FILES)
            fragment = root / "docs/dev/debt/changes/my-branch.md"
            fragment.parent.mkdir(parents=True, exist_ok=True)
            fragment.write_bytes(b"# libc\n\n## add Silent stubs \xff\n")
            with mock.patch.object(debt_report, "ROOT", root), contextlib.redirect_stderr(io.StringIO()) as errors:
                with self.assertRaises(SystemExit) as failure:
                    debt_report.main(["--json"])
            self.assertEqual(failure.exception.code, 2)
            self.assertIn(str(fragment), errors.getvalue())
            self.assertNotIn("Traceback", errors.getvalue())

    def test_identical_invalid_debt_documents_name_the_one_a_fragment_targets(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write(root, {**self.FILES, "docs/dev/debt/changes/my-branch.md": "# libc\n\n## add Silent stubs\n\n- [sceNew](../../../core/libs/prx/libc/Export.cpp) (libc) - new\n"})
            invalid = b"# technical debt \xff\n"
            other = root / "docs/dev/debt/libAudio.md"
            other.write_bytes(invalid)
            source = root / "docs/dev/debt/libc.md"
            source.write_bytes(invalid)
            with mock.patch.object(debt_report, "ROOT", root), contextlib.redirect_stderr(io.StringIO()) as errors:
                with self.assertRaises(SystemExit) as failure:
                    debt_report.main(["--json"])
            self.assertEqual(failure.exception.code, 2)
            self.assertIn(str(source), errors.getvalue())
            self.assertNotIn(str(other), errors.getvalue())

    def test_unknown_debt_file_is_a_usage_error(self):
        with contextlib.redirect_stderr(io.StringIO()) as errors, self.assertRaises(SystemExit) as raised:
            self.run_main(["libSceMissing"])
        self.assertEqual(raised.exception.code, 2)
        self.assertIn("no debt file: libSceMissing", errors.getvalue())

    def test_unknown_label_is_a_usage_error(self):
        with contextlib.redirect_stderr(io.StringIO()) as errors, self.assertRaises(SystemExit) as raised:
            self.run_main(["--label", "windwos"])
        self.assertEqual(raised.exception.code, 2)
        self.assertIn("windwos", errors.getvalue())

    def test_stale_link_filter_can_be_combined_with_another_label(self):
        code, output = self.run_main(["--json", "--label", "no-test", "--label", "stale?"])
        self.assertEqual(code, 0)
        self.assertEqual([row["line"] for row in json.loads(output)], [7])

    def test_broken_pipe_exits_cleanly_without_traceback(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            write(root, self.FILES)
            command = ("import sys; sys.path.insert(0, sys.argv[1]); import debt_report; "
                       "from pathlib import Path; debt_report.ROOT = Path(sys.argv[2]); "
                       "sys.exit(debt_report.main(['libSceExample']))")
            read_fd, write_fd = os.pipe()
            os.close(read_fd)
            try:
                process = subprocess.Popen(
                    [sys.executable, "-c", command, str(Path(debt_report.__file__).parent), str(root)],
                    stdout=write_fd,
                    stderr=subprocess.PIPE,
                )
            finally:
                os.close(write_fd)
            try:
                _, stderr_bytes = process.communicate(timeout=15)
            except subprocess.TimeoutExpired:
                process.kill()
                _, stderr_bytes = process.communicate()
                raise
        stderr = stderr_bytes.decode("utf-8", errors="replace")
        self.assertEqual(process.returncode, 0)
        self.assertEqual(stderr, "")

    def test_report_without_entries_is_empty(self):
        with tempfile.TemporaryDirectory() as directory:
            self.assertEqual(debt_report.report(Path(directory)), [])


class DebtFilesTests(unittest.TestCase):
    def tree(self, root):
        (root / debt_report.DEBT_DIR).mkdir(parents=True)
        (root / debt_report.DEBT).write_text("")
        for name in ("b.md", "a.md", "notes.txt"):
            (root / debt_report.DEBT_DIR / name).write_text("")
        (root / debt_report.DEBT_DIR / "dir.md").mkdir()

    def test_index_comes_first_then_sorted_markdown_files(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            self.tree(root)
            self.assertEqual(debt_report.debt_files(root), [root / debt_report.DEBT, root / debt_report.DEBT_DIR / "a.md", root / debt_report.DEBT_DIR / "b.md"])

    def test_libraries_filter_by_file_stem(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            self.tree(root)
            self.assertEqual(debt_report.debt_files(root, {"b"}), [root / debt_report.DEBT_DIR / "b.md"])
            self.assertEqual(debt_report.debt_files(root, {"missing"}), [])

    def test_missing_files_and_directories_are_empty(self):
        with tempfile.TemporaryDirectory() as name:
            self.assertEqual(debt_report.debt_files(Path(name)), [])


class DebtFileTests(unittest.TestCase):
    def test_debt_files_lists_the_top_file_and_library_files_and_filters(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / debt_report.DEBT).parent.mkdir(parents=True, exist_ok=True)
            (root / debt_report.DEBT).write_text('# top\n', encoding='utf-8')
            (root / debt_report.DEBT_DIR).mkdir(parents=True, exist_ok=True)
            (root / debt_report.DEBT_DIR / 'libA.md').write_text('# A\n', encoding='utf-8')
            (root / debt_report.DEBT_DIR / 'libB.md').write_text('# B\n', encoding='utf-8')
            self.assertEqual(debt_report.debt_files(root), [root / debt_report.DEBT, root / debt_report.DEBT_DIR / 'libA.md', root / debt_report.DEBT_DIR / 'libB.md'])
            self.assertEqual(debt_report.debt_files(root, {'libA'}), [root / debt_report.DEBT_DIR / 'libA.md'])


if __name__ == "__main__":
    unittest.main()
