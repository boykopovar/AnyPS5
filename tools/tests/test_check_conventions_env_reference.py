import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import check_conventions
from check_conventions import Check

DOC = "docs/dev/ENVIRONMENT.md"
SAMPLE = "core/libs/prx/libSceExample/Sample.cpp"
DOC_TEXT = "| `APS5_DOCUMENTED` | presence |\n| `APS5_GONE` | presence |\n"


def repository(root, base, head, target=None):
    def git(*args):
        subprocess.run(["git", "-c", f"safe.directory={root}", "-c", "core.autocrlf=false", "-c", "user.name=Conventions Test",
                        "-c", "user.email=test@example.com", "-c", "commit.gpgsign=false", "-c", "tag.gpgsign=false", *args],
                       cwd=root, capture_output=True, check=True)

    def apply(files):
        for path, text in files.items():
            target = root / path
            if text is None:
                target.unlink()
                continue
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(text.encode("utf-8"))

    git("init", "-q")
    apply(base)
    git("add", ".")
    git("commit", "-qm", "docs: add base")
    git("tag", "base")
    if target is not None:
        git("branch", "pull")
        apply(target)
        git("add", "-A")
        git("commit", "-qm", "docs: advance the target")
        git("tag", "target")
        git("checkout", "-q", "pull")
    apply(head)
    git("add", "-A")
    git("commit", "-qm", "feat: read a new name")


def findings_of(root, base, head, ref="base", directory="."):
    previous = os.getcwd()
    os.chdir(root / directory)
    try:
        check = Check(ref, "HEAD")
        check.env_reference()
        return check.findings
    finally:
        os.chdir(previous)


class EnvReferenceDiffTests(unittest.TestCase):
    def create_repository(self, base, head, target=None):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        root = Path(temporary.name)
        repository(root, base, head, target)
        return root

    def run_case(self, base, head, target=None, directory="."):
        root = self.create_repository(base, head, target)
        return findings_of(root, base, head, "base" if target is None else "target", directory)

    def test_a_check_from_a_subdirectory_reports_the_same_findings(self):
        other = "core/libs/prx/libSceExample/Other.cpp"
        base = {
            DOC: DOC_TEXT,
            SAMPLE: 'static bool a = std::getenv("APS5_DOCUMENTED") != nullptr;\n',
            other: 'static bool b = std::getenv("APS5_DOCUMENTED") != nullptr;\n',
        }
        target = {DOC: DOC_TEXT + "| `APS5_TARGET_ROW` | presence |\n"}
        head = {
            DOC: "| `APS5_DOCUMENTED` | presence |\n",
            SAMPLE: base[SAMPLE] + 'static bool c = std::getenv("APS5_NEW_READ") != nullptr;\n'
                    'static bool d = std::getenv("APS5_TARGET_ROW") != nullptr;\n',
            other: None,
        }
        expected = [("env-reference", SAMPLE, 2, f"APS5_NEW_READ is read here but has no row in {DOC}")]
        root = self.create_repository(base, head, target)
        for directory in (".", "core", "core/libs/prx/libSceExample", "docs/dev"):
            with self.subTest(directory=directory):
                self.assertEqual(findings_of(root, base, head, "target", directory), expected)

    def test_a_unicode_line_separator_inside_a_line_does_not_split_git_output(self):
        base = {DOC: DOC_TEXT, SAMPLE: "int unrelated;\n"}
        for separator in (" ", " ", "\x85", "\x0c", "\x0b"):
            with self.subTest(separator=repr(separator)):
                head = {SAMPLE: base[SAMPLE] + f'auto text = "a{separator}b"; auto value = std::getenv("APS5_NEW_READ");\n'}
                root = self.create_repository(base, head)
                self.assertEqual(findings_of(root, base, head), [("env-reference", SAMPLE, 2,
                                                                  f"APS5_NEW_READ is read here but has no row in {DOC}")])
                subject = f"fix(tools): keep{separator}going with more"
                subprocess.run(["git", "-c", f"safe.directory={root}", "-c", "user.name=Conventions Test", "-c", "user.email=test@example.com",
                                "-c", "commit.gpgsign=false", "commit", "-q", "--allow-empty", "-m", subject],
                               cwd=root, capture_output=True, check=True)
                previous = os.getcwd()
                os.chdir(root)
                try:
                    check = Check("base", "HEAD")
                    check.commits()
                    self.assertEqual(check.findings, [])
                finally:
                    os.chdir(previous)

    def test_a_new_read_of_a_name_only_mentioned_in_a_description_is_reported(self):
        base = {DOC: "| `APS5_DOCUMENTED` | presence | replaces `APS5_NEW_READ` |\n", SAMPLE: "int unrelated;\n"}
        head = {SAMPLE: base[SAMPLE] + 'auto value = std::getenv("APS5_NEW_READ");\n'}
        self.assertEqual(self.run_case(base, head), [("env-reference", SAMPLE, 2,
                                                    f"APS5_NEW_READ is read here but has no row in {DOC}")])

    def test_removing_a_row_whose_name_another_row_mentions_is_reported(self):
        base = {DOC: "| `APS5_DOCUMENTED` | presence |\n| `APS5_GONE` | presence | unlike `APS5_DOCUMENTED` |\n",
                SAMPLE: 'auto value = std::getenv("APS5_DOCUMENTED");\n'}
        head = {DOC: "| `APS5_GONE` | presence | unlike `APS5_DOCUMENTED` |\n"}
        self.assertEqual(self.run_case(base, head), [("env-reference", DOC, 0,
                                                    "APS5_DOCUMENTED is still read by the code but this pull request removes its row")])

    def test_fencing_an_existing_row_reports_it_as_removed(self):
        base = {DOC: DOC_TEXT, SAMPLE: 'static bool a = std::getenv("APS5_DOCUMENTED") != nullptr;\n'}
        head = {DOC: "```markdown\n" + DOC_TEXT + "```\n"}
        self.assertEqual(self.run_case(base, head), [("env-reference", DOC, 0,
                                                    "APS5_DOCUMENTED is still read by the code but this pull request removes its row")])

    def test_editing_a_description_that_mentions_a_name_keeps_its_row(self):
        base = {DOC: "| `APS5_DOCUMENTED` | presence |\n| `APS5_GONE` | presence | unlike `APS5_DOCUMENTED` |\n",
                SAMPLE: 'auto value = std::getenv("APS5_DOCUMENTED");\n'}
        head = {DOC: "| `APS5_DOCUMENTED` | presence |\n| `APS5_GONE` | presence | see `APS5_DOCUMENTED` |\n"}
        self.assertEqual(self.run_case(base, head), [])

    def test_a_tool_read_is_checked_and_a_tool_fixture_is_not(self):
        read = "import os\nvalue = os.environ.get('%s')\n"
        findings = self.run_case({DOC: DOC_TEXT}, {"tools/reader.py": read % "ANYPS5_TOOL",
                                                   "tools/tests/test_reader.py": read % "ANYPS5_FIXTURE"})
        self.assertEqual([finding for finding in findings if "ANYPS5_FIXTURE" in str(finding)], [])
        self.assertEqual(len([finding for finding in findings if "ANYPS5_TOOL" in str(finding)]), 1)

    def test_python_triple_quoted_reader_example_is_not_reported(self):
        source = (DOC, "tools/demo.py")
        head = {"tools/demo.py": '"""Example:\n'
                'os.environ.get("APS5_FAKE")\n'
                '"""\n'
                'value = os.environ.get("APS5_REAL")\n'}
        self.assertEqual(self.run_case({DOC: DOC_TEXT}, head),
                         [("env-reference", source[1], 4,
                           f"APS5_REAL is read here but has no row in {DOC}")])

    def test_python_triple_quoted_example_does_not_keep_a_removed_row_alive(self):
        base = {DOC: "| `APS5_DOCUMENTED` | presence |\n",
                "tools/demo.py": 'value = os.environ.get("APS5_DOCUMENTED")\n'}
        head = {DOC: "", "tools/demo.py": '"""Example:\n'
                'os.environ.get("APS5_DOCUMENTED")\n'
                '"""\n'
                'value = None\n'}
        self.assertEqual(self.run_case(base, head), [])

    def test_a_new_spaced_read_is_reported_at_its_line(self):
        base = {DOC: DOC_TEXT, SAMPLE: "int unrelated;\n"}
        head = {SAMPLE: base[SAMPLE] + 'auto value = !std::getenv \t("APS5_NEW_READ");\n'}
        self.assertEqual(self.run_case(base, head), [("env-reference", SAMPLE, 2,
                                                    f"APS5_NEW_READ is read here but has no row in {DOC}")])

    def test_a_new_switch_on_literal_is_reported_at_its_line(self):
        base = {DOC: DOC_TEXT, SAMPLE: "int unrelated;\n"}
        head = {SAMPLE: base[SAMPLE] + 'auto value = SwitchOn ("APS5_NEW_READ");\n'
                'auto unrelated = MySwitchOn("APS5_OTHER_READ");\n'}
        self.assertEqual(self.run_case(base, head), [("env-reference", SAMPLE, 2,
                                                    f"APS5_NEW_READ is read here but has no row in {DOC}")])

    def test_wrapping_a_switch_on_call_keeps_its_documented_name(self):
        base = {DOC: DOC_TEXT, SAMPLE: 'auto value = SwitchOn("APS5_DOCUMENTED");\n'}
        head = {SAMPLE: 'auto value = SwitchOn(\n    "APS5_DOCUMENTED");\n'}
        self.assertEqual(self.run_case(base, head), [])

    def test_a_new_multiline_switch_on_read_is_reported_at_the_call(self):
        base = {DOC: DOC_TEXT, SAMPLE: "int unrelated;\n"}
        head = {SAMPLE: base[SAMPLE] + 'auto value = SwitchOn(\n    "APS5_NEW_READ");\n'}
        self.assertEqual(self.run_case(base, head), [("env-reference", SAMPLE, 2,
                                                    f"APS5_NEW_READ is read here but has no row in {DOC}")])

    def test_switch_on_addition_works_from_a_subdirectory_with_git_color(self):
        base = {DOC: DOC_TEXT, SAMPLE: "int unrelated;\n"}
        head = {SAMPLE: 'auto value = SwitchOn("APS5_NEW_READ");\n'}
        root = self.create_repository(base, head)
        subprocess.run(["git", "config", "color.grep", "always"], cwd=root, check=True)
        expected = [("env-reference", SAMPLE, 1, f"APS5_NEW_READ is read here but has no row in {DOC}")]
        self.assertEqual(findings_of(root, base, head, directory="core"), expected)

    def test_a_wrapped_getenv_keeps_a_name_after_switch_on_is_removed(self):
        base = {DOC: DOC_TEXT, SAMPLE: 'auto value = SwitchOn("APS5_DOCUMENTED");\n',
                "core/Other.cpp": 'auto value = std::getenv(\n    "APS5_DOCUMENTED");\n'}
        head = {SAMPLE: "int unrelated;\n"}
        self.assertEqual(self.run_case(base, head), [])

    def test_a_python_read_keeps_its_row_when_a_cpp_read_is_removed(self):
        base = {
            DOC: DOC_TEXT,
            SAMPLE: 'auto value = std::getenv("APS5_DOCUMENTED");\n',
            "core/Other.cpp": 'auto value = SwitchOn("APS5_GONE");\n',
            "core/settings.py": 'import os\nvalue = os.getenv("APS5_DOCUMENTED")\n',
        }
        self.assertEqual(self.run_case(base, {SAMPLE: "int unrelated;\n"}), [])

    def test_switch_on_in_a_comment_does_not_keep_a_row(self):
        base = {DOC: DOC_TEXT, SAMPLE: 'auto value = SwitchOn("APS5_DOCUMENTED");\n'}
        head = {SAMPLE: '// SwitchOn("APS5_DOCUMENTED");\n'}
        self.assertEqual(self.run_case(base, head), [("env-reference", DOC, 0,
                                                    "APS5_DOCUMENTED has a row but the code no longer reads it")])

    def test_replacing_getenv_with_switch_on_keeps_the_row(self):
        base = {DOC: DOC_TEXT, SAMPLE: 'auto value = std::getenv("APS5_DOCUMENTED");\n'}
        head = {SAMPLE: 'auto value = SwitchOn("APS5_DOCUMENTED");\n'}
        self.assertEqual(self.run_case(base, head), [])

    def test_getenv_in_a_comment_does_not_keep_a_removed_switch_on_row(self):
        base = {DOC: DOC_TEXT, SAMPLE: 'auto value = SwitchOn("APS5_DOCUMENTED");\n',
                "core/Other.cpp": '// std::getenv("APS5_DOCUMENTED");\n'}
        head = {SAMPLE: "int unrelated;\n"}
        self.assertEqual(self.run_case(base, head), [("env-reference", DOC, 0,
                                                    "APS5_DOCUMENTED has a row but the code no longer reads it")])

    def test_getenv_in_a_comment_does_not_keep_a_removed_getenv_row(self):
        base = {DOC: DOC_TEXT, SAMPLE: 'auto value = std::getenv("APS5_DOCUMENTED");\n'}
        head = {SAMPLE: '// std::getenv("APS5_DOCUMENTED");\n'}
        self.assertEqual(self.run_case(base, head), [("env-reference", DOC, 0,
                                                    "APS5_DOCUMENTED has a row but the code no longer reads it")])

    def test_apostrophe_in_if_zero_does_not_hide_a_later_live_getenv(self):
        other = "core/Other.cpp"
        base = {
            DOC: DOC_TEXT,
            SAMPLE: 'auto value = std::getenv("APS5_DOCUMENTED");\n',
            other: '#if 0\nit\'s disabled\n#endif\nauto keep = std::getenv("APS5_DOCUMENTED");\n#if 0\ndon\'t remove\n#endif\n',
        }
        self.assertEqual(self.run_case(base, {SAMPLE: "int unrelated;\n"}), [])

    def test_apostrophe_in_if_zero_does_not_hide_a_later_identifier_getenv(self):
        other = "core/Other.cpp"
        base = {
            DOC: DOC_TEXT,
            SAMPLE: 'auto value = std::getenv("APS5_DOCUMENTED");\n',
            other: ('constexpr const char* ReadName = "APS5_DOCUMENTED";\n'
                    '#if 0\nit\'s disabled\n#endif\nauto keep = std::getenv(ReadName);\n#if 0\ndon\'t remove\n#endif\n'),
        }
        self.assertEqual(self.run_case(base, {SAMPLE: "int unrelated;\n"}), [])

    def test_included_textual_headers_are_checked_in_source_verification(self):
        for suffix in (".inc", ".tpp"):
            header = f"core/libs/prx/libSceExample/Table{suffix}"
            with self.subTest(suffix=suffix, case="dropping-row"):
                base = {DOC: DOC_TEXT, header: 'auto keep = std::getenv("APS5_DOCUMENTED");\n'}
                head = {DOC: "| `APS5_GONE` | presence |\n"}
                self.assertEqual(self.run_case(base, head), [("env-reference", DOC, 0,
                                                            "APS5_DOCUMENTED is still read by the code but this pull request removes its row")])
            with self.subTest(suffix=suffix, case="removing-other-read"):
                base = {
                    DOC: DOC_TEXT,
                    SAMPLE: 'auto value = std::getenv("APS5_DOCUMENTED");\n',
                    header: 'auto keep = std::getenv("APS5_DOCUMENTED");\n',
                }
                self.assertEqual(self.run_case(base, {SAMPLE: "int unrelated;\n"}), [])
            with self.subTest(suffix=suffix, case="commented-only"):
                base = {
                    DOC: DOC_TEXT,
                    SAMPLE: 'auto value = std::getenv("APS5_DOCUMENTED");\n',
                    header: '// auto keep = std::getenv("APS5_DOCUMENTED");\n',
                }
                self.assertEqual(self.run_case(base, {SAMPLE: "int unrelated;\n"}), [("env-reference", DOC, 0,
                                                            "APS5_DOCUMENTED has a row but the code no longer reads it")])

    def test_spliced_char_literal_does_not_hide_a_later_live_getenv(self):
        other = "core/Other.cpp"
        for newline in ("\n", "\r\n"):
            for literal in (
                f"'\\{newline}x'",
                f"'\\\\{newline}''",
                f"'\\\\{newline}\\{newline}''",
                f"'\\\\\\{newline}'",
                f"'\\\\{newline}n'",
            ):
                with self.subTest(newline=newline, literal=literal):
                    base = {
                        DOC: DOC_TEXT,
                        SAMPLE: 'auto value = std::getenv("APS5_DOCUMENTED");\n',
                        other: f"auto c = {literal}; auto keep = std::getenv(\"APS5_DOCUMENTED\"); auto d = 'y';\n",
                    }
                    self.assertEqual(self.run_case(base, {SAMPLE: "int unrelated;\n"}), [])

    def test_removing_the_last_multiline_switch_on_read_reports_its_row(self):
        base = {DOC: DOC_TEXT, SAMPLE: 'auto value = SwitchOn(\n    "APS5_DOCUMENTED");\n'}
        head = {SAMPLE: "int unrelated;\n"}
        self.assertEqual(self.run_case(base, head), [("env-reference", DOC, 0,
                                                    "APS5_DOCUMENTED has a row but the code no longer reads it")])

    def test_switch_on_read_through_an_included_constant_keeps_its_documented_name(self):
        base = {DOC: DOC_TEXT, SAMPLE: 'auto value = SwitchOn("APS5_DOCUMENTED");\n'}
        head = {
            SAMPLE: '#include "Settings.hpp"\nauto value = SwitchOn(SwitchName);\n',
            "core/libs/prx/libSceExample/Settings.hpp": '#include "SwitchName.hpp"\n',
            "core/libs/prx/libSceExample/SwitchName.hpp": 'inline constexpr const char* SwitchName = "APS5_DOCUMENTED";\n',
        }
        self.assertEqual(self.run_case(base, head), [])

    def test_getenv_through_an_included_constant_keeps_a_name_after_the_last_switch_on_is_removed(self):
        base = {
            DOC: DOC_TEXT,
            SAMPLE: 'auto value = SwitchOn("APS5_DOCUMENTED");\n',
            "core/Other.cpp": '#include "Settings.hpp"\nauto value = std::getenv(ReadName);\n',
            "core/Settings.hpp": '#include "Name.hpp"\n',
            "core/Name.hpp": 'inline constexpr const char* ReadName = "APS5_DOCUMENTED";\n',
        }
        self.assertEqual(self.run_case(base, {SAMPLE: "int unrelated;\n"}), [])

    def test_switch_on_read_through_a_constant_keeps_its_required_row(self):
        base = {DOC: DOC_TEXT,
                SAMPLE: 'constexpr auto SwitchName = "APS5_DOCUMENTED";\nauto value = SwitchOn(SwitchName);\n'}
        head = {DOC: "| `APS5_GONE` | presence |\n"}
        self.assertEqual(self.run_case(base, head), [("env-reference", DOC, 0,
                                                    "APS5_DOCUMENTED is still read by the code but this pull request removes its row")])

    def test_a_new_read_in_a_path_with_spaces_is_reported_at_its_exact_path(self):
        spaced = "core/my dir/a b.cpp"
        base = {DOC: DOC_TEXT, SAMPLE: "int unrelated;\n"}
        head = {spaced: 'auto value = std::getenv("APS5_NEW_READ");\n'}
        self.assertEqual(self.run_case(base, head), [("env-reference", spaced, 1,
                                                    f"APS5_NEW_READ is read here but has no row in {DOC}")])

    def test_a_new_multiline_getenv_is_reported_at_the_call(self):
        base = {DOC: DOC_TEXT, SAMPLE: "int unrelated;\n"}
        head = {SAMPLE: 'auto value = std::getenv(\n    "APS5_NEW_READ");\n'}
        self.assertEqual(self.run_case(base, head), [("env-reference", SAMPLE, 1,
                                                    f"APS5_NEW_READ is read here but has no row in {DOC}")])

    def test_removing_the_last_multiline_getenv_reports_its_retained_row(self):
        base = {DOC: DOC_TEXT, SAMPLE: 'auto value = std::getenv(\n    "APS5_DOCUMENTED");\n'}
        head = {SAMPLE: "int unrelated;\n"}
        self.assertEqual(self.run_case(base, head), [("env-reference", DOC, 0,
                                                    "APS5_DOCUMENTED has a row but the code no longer reads it")])

    def test_rewrapping_a_documented_getenv_keeps_its_row(self):
        base = {DOC: DOC_TEXT, SAMPLE: 'auto value = std::getenv("APS5_DOCUMENTED");\n'}
        head = {SAMPLE: 'auto value = std::getenv(\n    "APS5_DOCUMENTED");\n'}
        self.assertEqual(self.run_case(base, head), [])

    def test_removing_a_compact_read_keeps_a_row_still_used_by_a_spaced_read(self):
        other = "core/libs/prx/libSceExample/Other.cpp"
        base = {
            DOC: DOC_TEXT,
            SAMPLE: 'auto a = std::getenv("APS5_DOCUMENTED");\n',
            other: 'auto b = _wgetenv \t(L"APS5_DOCUMENTED");\n',
        }
        self.assertEqual(self.run_case(base, {SAMPLE: "int unrelated;\n"}), [])

    def test_a_removed_row_is_reported_when_a_spaced_read_remains(self):
        base = {DOC: DOC_TEXT, SAMPLE: 'auto value = std::getenv \t("APS5_DOCUMENTED");\n'}
        head = {DOC: "| `APS5_GONE` | presence |\n"}
        self.assertEqual(self.run_case(base, head), [("env-reference", DOC, 0,
                                                    "APS5_DOCUMENTED is still read by the code but this pull request removes its row")])

    def test_a_new_mebibyte_read_is_reported_at_its_line(self):
        base = {DOC: DOC_TEXT, SAMPLE: "int unrelated;\n"}
        head = {SAMPLE: base[SAMPLE] + 'auto bytes = MebibytesFromEnvironment("APS5_NEW_READ", 64);\n'}
        self.assertEqual(self.run_case(base, head), [("env-reference", SAMPLE, 2,
                                                    f"APS5_NEW_READ is read here but has no row in {DOC}")])

    def test_a_removed_row_is_reported_when_a_mebibyte_read_remains(self):
        base = {DOC: DOC_TEXT, SAMPLE: 'auto bytes = MebibytesFromEnvironment("APS5_DOCUMENTED", 64);\n'}
        head = {DOC: "| `APS5_GONE` | presence |\n"}
        self.assertEqual(self.run_case(base, head), [("env-reference", DOC, 0,
                                                    "APS5_DOCUMENTED is still read by the code but this pull request removes its row")])

    def test_only_a_name_the_pull_request_adds_is_reported_at_its_line(self):
        base = {
            DOC: DOC_TEXT,
            SAMPLE: 'static bool a = std::getenv("APS5_DOCUMENTED") != nullptr;\n'
                    'static bool b = std::getenv("APS5_OLD_UNDOCUMENTED") != nullptr;\n',
        }
        added = 'static bool c = std::getenv("APS5_NEW_READ") != nullptr;\n'
        head = {SAMPLE: base[SAMPLE] + added}
        findings = self.run_case(base, head)
        self.assertEqual(findings, [("env-reference", SAMPLE, 3,
                                     f"APS5_NEW_READ is read here but has no row in {DOC}")])

    def test_a_branch_without_the_document_still_reports_its_new_reads(self):
        base = {SAMPLE: "int unrelated;\n"}
        head = {SAMPLE: 'static bool a = std::getenv("APS5_NEW_READ") != nullptr;\n'}
        findings = self.run_case(base, head)
        self.assertEqual([(rule, detail) for rule, _, _, detail in findings],
                         [("env-reference", f"APS5_NEW_READ is read here but has no row in {DOC}")])

    def test_a_row_is_reported_when_the_pull_request_removes_its_last_read(self):
        base = {
            DOC: DOC_TEXT,
            SAMPLE: 'static bool a = std::getenv("APS5_DOCUMENTED") != nullptr;\n'
                    'static bool b = std::getenv("APS5_GONE") != nullptr;\n',
        }
        head = {SAMPLE: 'static bool a = std::getenv("APS5_DOCUMENTED") != nullptr;\n'}
        findings = self.run_case(base, head)
        self.assertEqual(findings, [("env-reference", DOC, 0,
                                     "APS5_GONE has a row but the code no longer reads it")])

    def test_removing_one_of_two_reads_keeps_the_row(self):
        other = "core/libs/prx/libSceExample/Other.cpp"
        base = {
            DOC: DOC_TEXT,
            SAMPLE: 'static bool a = std::getenv("APS5_DOCUMENTED") != nullptr;\n',
            other: 'static bool b = std::getenv("APS5_DOCUMENTED") != nullptr;\n',
        }
        head = {other: None}
        self.assertEqual(self.run_case(base, head), [])

    def test_a_name_the_pull_request_does_not_touch_is_not_reported(self):
        base = {
            DOC: DOC_TEXT,
            SAMPLE: 'static bool b = std::getenv("APS5_OLD_UNDOCUMENTED") != nullptr;\n',
        }
        head = {SAMPLE: base[SAMPLE] + "int unrelated;\n"}
        self.assertEqual(self.run_case(base, head), [])

    def test_a_row_the_pull_request_removes_is_reported_while_the_code_still_reads_it(self):
        base = {
            DOC: DOC_TEXT,
            SAMPLE: 'static bool a = std::getenv("APS5_DOCUMENTED") != nullptr;\n',
        }
        head = {DOC: "| `APS5_GONE` | presence |\n"}
        self.assertEqual(self.run_case(base, head), [("env-reference", DOC, 0,
                                                      "APS5_DOCUMENTED is still read by the code but this pull request removes its row")])

    def test_a_removed_row_is_kept_quiet_when_the_code_stops_reading_it_too(self):
        base = {
            DOC: DOC_TEXT,
            SAMPLE: 'static bool a = std::getenv("APS5_DOCUMENTED") != nullptr;\n'
                    'static bool b = std::getenv("APS5_GONE") != nullptr;\n',
        }
        head = {
            DOC: "| `APS5_DOCUMENTED` | presence |\n",
            SAMPLE: 'static bool a = std::getenv("APS5_DOCUMENTED") != nullptr;\n',
        }
        self.assertEqual(self.run_case(base, head), [])

    def test_an_added_line_starting_with_plus_does_not_shift_the_reported_line(self):
        base = {DOC: DOC_TEXT, SAMPLE: "int a;\n"}
        head = {SAMPLE: "int a;\n+++x;\n" 'static bool b = std::getenv("APS5_NEW_READ") != nullptr;\n'}
        findings = self.run_case(base, head)
        self.assertEqual(findings, [("env-reference", SAMPLE, 3,
                                     f"APS5_NEW_READ is read here but has no row in {DOC}")])

    def test_a_removed_line_starting_with_minus_still_counts_as_a_removed_read(self):
        base = {
            DOC: DOC_TEXT,
            SAMPLE: '--x; std::getenv("APS5_GONE") != nullptr;\n',
        }
        head = {SAMPLE: "int unrelated;\n"}
        self.assertEqual(self.run_case(base, head), [("env-reference", DOC, 0,
                                                      "APS5_GONE has a row but the code no longer reads it")])

    def test_a_row_the_target_added_after_the_branch_point_documents_the_read(self):
        base = {SAMPLE: "int unrelated;\n"}
        target = {DOC: "| `APS5_NEW_READ` | presence |\n"}
        head = {SAMPLE: 'static bool a = std::getenv("APS5_NEW_READ") != nullptr;\n'}
        self.assertEqual(self.run_case(base, head, target), [])

    def test_a_read_the_target_does_not_document_is_still_reported(self):
        base = {SAMPLE: "int unrelated;\n"}
        target = {DOC: DOC_TEXT}
        head = {SAMPLE: 'static bool a = std::getenv("APS5_NEW_READ") != nullptr;\n'}
        self.assertEqual(self.run_case(base, head, target), [("env-reference", SAMPLE, 1,
                                                              f"APS5_NEW_READ is read here but has no row in {DOC}")])

    def test_a_row_the_pull_request_removes_is_reported_although_the_target_keeps_it(self):
        base = {
            DOC: DOC_TEXT,
            SAMPLE: 'static bool a = std::getenv("APS5_DOCUMENTED") != nullptr;\n',
        }
        target = {"core/libs/prx/libSceExample/Other.cpp": "int other;\n"}
        head = {DOC: "| `APS5_GONE` | presence |\n"}
        self.assertEqual(self.run_case(base, head, target), [("env-reference", DOC, 0,
                                                              "APS5_DOCUMENTED is still read by the code but this pull request removes its row")])

    def test_brace_scopes_names_nested_namespaces(self):
        scopes = check_conventions.brace_scopes("namespace A { namespace B { int x = 1; } }\n")
        keys = {key for _, _, key in scopes}
        self.assertIn(("namespace", "::A"), keys)
        self.assertIn(("namespace", "::A::B"), keys)
        for start, end, _ in scopes:
            self.assertLess(start, end)

    def test_scope_chain_lists_enclosing_scopes_innermost_first(self):
        scopes = check_conventions.brace_scopes("namespace A { namespace B { int x = 1; } }\n")
        chain = check_conventions.scope_chain(scopes, 35)
        self.assertEqual(chain[0], ("namespace", "::A::B"))
        self.assertIn(("namespace", "::A"), chain)
        self.assertEqual(check_conventions.scope_chain(scopes, 0), [("namespace", "")])

    def test_constant_value_uses_a_definition_visible_from_the_position(self):
        scopes = check_conventions.brace_scopes("namespace A { namespace B { int x = 1; } }\n")
        outer = ("namespace", "::A")
        self.assertEqual(check_conventions.constant_value(([("K", 5, 0, outer)], scopes), "K", 35), 5)
        self.assertEqual(check_conventions.constant_value(([("K", 5, 0, ("namespace", "::Z"))], scopes), "K", 35), 0)
        self.assertEqual(check_conventions.constant_value(([("K", 5, 0, outer)], scopes), "Missing", 35), 0)

    def test_library_names_the_prx_library_folder(self):
        self.assertEqual(check_conventions.library('core/libs/prx/libX/Export.cpp'), 'libX')


if __name__ == "__main__":
    unittest.main()
