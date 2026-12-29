import contextlib
import io
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import check_conventions
from check_conventions import STUB_BODY, SYSTEM_DEPENDENCY, Check, function_body, is_debt, links, output, python_comments, cmake_comments, silent_stub_debt

CONVENTIONS_TEST_SHARDS = 12


def git_test_env(root):
    env = {key: value for key, value in os.environ.items()
           if key not in ("GITHUB_EVENT_PATH", "GITHUB_STEP_SUMMARY", "GITHUB_ACTIONS", "GIT_CONFIG_PARAMETERS")}
    env.update(
        GIT_AUTHOR_NAME="Conventions Test",
        GIT_AUTHOR_EMAIL="test@example.com",
        GIT_COMMITTER_NAME="Conventions Test",
        GIT_COMMITTER_EMAIL="test@example.com",
        GIT_CONFIG_COUNT="3",
        GIT_CONFIG_KEY_0="commit.gpgsign",
        GIT_CONFIG_VALUE_0="false",
        GIT_CONFIG_KEY_1="safe.directory",
        GIT_CONFIG_VALUE_1=str(root),
        GIT_CONFIG_KEY_2="maintenance.auto",
        GIT_CONFIG_VALUE_2="false",
    )
    return env


def run_git(root, *args):
    return subprocess.run(
        ["git", *args],
        cwd=root,
        capture_output=True,
        text=True,
        check=True,
        env=git_test_env(root),
    ).stdout


def create_template_repo(files=None, message="test: add convention fixture"):
    directory = tempfile.TemporaryDirectory()
    root = Path(directory.name) / "repo"
    root.mkdir()
    run_git(root, "init", "-q")
    if files:
        for relative, content in files.items():
            target = root / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(content, encoding="utf-8")
        run_git(root, "add", ".")
        run_git(root, "commit", "-qm", message)
    return directory, root


def run_checker_in_process(root, base="HEAD~1", head="HEAD"):
    previous_cwd = Path.cwd()
    previous_env = os.environ.copy()
    env = git_test_env(root)
    captured = io.StringIO()
    try:
        os.environ.clear()
        os.environ.update(env)
        os.chdir(root)
        with contextlib.redirect_stdout(captured):
            check = Check(base, head)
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
            code = output(check, "boykopovar/AnyPS5")
    finally:
        os.chdir(previous_cwd)
        os.environ.clear()
        os.environ.update(previous_env)
    return subprocess.CompletedProcess([], code, captured.getvalue(), "")


def iter_test_cases(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from iter_test_cases(test)
        else:
            yield test


def discovered_test_cases():
    suite = unittest.defaultTestLoader.loadTestsFromModule(sys.modules[__name__])
    return sorted(iter_test_cases(suite), key=lambda test: test.id())


def conventions_test_shard(shard, shard_count=CONVENTIONS_TEST_SHARDS):
    if shard_count <= 0 or shard < 0 or shard >= shard_count:
        raise ValueError("shard index must be within the shard count")
    tests = discovered_test_cases()
    return unittest.TestSuite(test for index, test in enumerate(tests) if index % shard_count == shard)


class TestShardTests(unittest.TestCase):
    def test_shards_discover_each_case_once(self):
        discovered = [test.id() for test in discovered_test_cases()]
        sharded = [test.id() for shard in range(CONVENTIONS_TEST_SHARDS)
                   for test in iter_test_cases(conventions_test_shard(shard))]
        self.assertEqual(sorted(sharded), sorted(discovered))
        self.assertEqual(len(sharded), len(set(sharded)))
        self.assertTrue(all(len(list(iter_test_cases(conventions_test_shard(shard)))) > 0
                            for shard in range(CONVENTIONS_TEST_SHARDS)))


class FunctionBodyTests(unittest.TestCase):
    def test_line_comments_preserve_following_statements(self):
        sources = (
            "int APS5_VABI sceExample() {\n// pending implementation\nreturn 0;\n}",
            "int APS5_VABI sceExample() // pending implementation\n{\nreturn 0;\n}",
            "int APS5_VABI sceExample() {\n(void)arg; // unused argument\nreturn 0;\n}",
            "int APS5_VABI sceExample() {\n// ignored } ; { tokens\nreturn 0;\n}",
        )
        for source in sources:
            with self.subTest(source=source):
                body = function_body(source.splitlines(), 0)
                self.assertIsNotNone(body)
                self.assertIsNotNone(STUB_BODY.fullmatch(body))

    def test_line_comment_does_not_turn_an_implementation_into_a_stub(self):
        source = "int APS5_VABI sceExample() {\n// validate the request\nvalidate();\nreturn 0;\n}"
        body = function_body(source.splitlines(), 0)
        self.assertEqual(body, "validate();return0;")
        self.assertIsNone(STUB_BODY.fullmatch(body))

    def test_block_comments_preserve_following_statements(self):
        source = "int APS5_VABI sceExample() {\n/* pending\nimplementation */\nreturn 0;\n}"
        self.assertEqual(function_body(source.splitlines(), 0), "return0;")

    def test_comment_markers_and_braces_in_strings_are_ignored(self):
        source = 'int APS5_VABI sceExample() {\nuse("// }", "/* { */");\nreturn 0;\n}'
        self.assertEqual(function_body(source.splitlines(), 0), 'use("","");return0;')

    def test_raw_literal_braces_and_comments_preserve_following_statements(self):
        source = 'int APS5_VABI sceExample() {\nuse(R"json({"brace":"}","comment":"/* hidden */"})json");\nvalidate();\nreturn 0;\n}'
        body = function_body(source.splitlines(), 0)
        self.assertEqual(body, 'use("");validate();return0;')
        self.assertIsNone(STUB_BODY.fullmatch(body))

    def test_raw_literal_return_keeps_a_literal_sentinel(self):
        source = 'const char* APS5_VABI sceExample() { return R"json({"url":"https://example.test"})json"; }'
        body = function_body(source.splitlines(), 0)
        self.assertEqual(body, 'return"";')
        self.assertIsNone(STUB_BODY.fullmatch(body))

    def test_apostrophes_in_comments_do_not_open_character_literals(self):
        source = "int APS5_VABI sceExample() {\n// don't fail here\nvalidate();\n// it's fine\nreturn 0;\n}"
        body = function_body(source.splitlines(), 0)
        self.assertEqual(body, "validate();return0;")
        self.assertIsNone(STUB_BODY.fullmatch(body))
        source = "int APS5_VABI sceExample() {\n/* don't */\nreturn 0;\n}\nstatic const char Separator = '/';"
        self.assertEqual(function_body(source.splitlines(), 0), "return0;")
        source = "int APS5_VABI sceExample() {\nuse(\"http://x\"); // isn't a stub\nreturn 0;\n}"
        self.assertEqual(function_body(source.splitlines(), 0), 'use("");return0;')

    def test_declaration_has_no_body(self):
        source = "int APS5_VABI sceExample();\nint APS5_VABI sceOther() { return 0; }"
        self.assertIsNone(function_body(source.splitlines(), 0))

    def test_unterminated_function_has_no_body(self):
        source = "int APS5_VABI sceExample() {\n// pending implementation\nreturn 0;"
        self.assertIsNone(function_body(source.splitlines(), 0))


class RawLiteralCommentTests(unittest.TestCase):
    path = "core/example.cpp"

    def findings(self, source, added):
        check = Check.__new__(Check)
        check.tree = set()
        check.status = {}
        check.findings = []
        check.deletions = {}
        lines = source.split("\n")
        check.added = {self.path: [(number, lines[number - 1]) for number in added]}
        with patch.object(check, "show", return_value=source), patch.object(check, "duplicates"):
            check.code()
        return check.findings

    def test_isolated_checker_loads_its_trusted_sibling_from_another_directory(self):
        checker = Path(__file__).resolve().parents[1] / "check_conventions.py"
        with tempfile.TemporaryDirectory() as directory:
            Path(directory, "nid_names.py").write_text('raise RuntimeError("untrusted current directory")\n', encoding="utf-8")
            result = subprocess.run([sys.executable, "-I", str(checker), "--help"], cwd=directory, capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("check a branch", result.stdout)

    def test_raw_url_does_not_create_a_comment(self):
        source = 'static const char* Metadata = R"json({"url":"https://example.test"})json";'
        self.assertEqual(self.findings(source, [1]), [])

    def test_blank_added_cpp_lines_preserve_positions(self):
        for source, added in (("\n", [1]), ("int value;\n\n", [2])):
            with self.subTest(source=source):
                self.assertEqual(self.findings(source, added), [])

    def test_unicode_separators_in_literals_keep_physical_lines(self):
        for separator in ("\x85", "\u2028", "\u2029"):
            with self.subTest(separator=separator):
                source = f'static const char* Metadata = R"text(https://example.test/{separator}more)text";\nint value; // pending\n'
                self.assertEqual(self.findings(source, [1, 2]), [("comment", self.path, 2, "")])

    def test_added_line_inside_an_existing_multiline_raw_literal_is_not_a_comment(self):
        source = 'static const char* Metadata = R"text(\nhttps://example.test/metadata\n)text";\n'
        self.assertEqual(self.findings(source, [2]), [])

    def test_actual_comment_after_a_raw_literal_retains_its_line(self):
        for comment in ("// pending implementation", "/* pending implementation */"):
            with self.subTest(comment=comment):
                source = f'static const char* Metadata = R"text(\nhttps://example.test/metadata\n)text"; {comment}\n'
                self.assertEqual(self.findings(source, [2, 3]), [("comment", self.path, 3, "")])

    def test_quotes_and_raw_looking_text_do_not_hide_actual_comments(self):
        for comment in ('// " R"text(https://example.test)text"', '/* " R"text(https://example.test)text" */'):
            with self.subTest(comment=comment):
                self.assertEqual(self.findings(comment, [1]), [("comment", self.path, 1, "")])


class LicenseHeaderCommentTests(unittest.TestCase):
    path = "core/example.cpp"

    def findings(self, source, added):
        check = Check.__new__(Check)
        check.tree = set()
        check.status = {}
        check.findings = []
        check.deletions = {}
        lines = source.split("\n")
        check.added = {self.path: [(number, lines[number - 1]) for number in added]}
        with patch.object(check, "show", return_value=source), patch.object(check, "duplicates"):
            check.code()
        return check.findings

    def test_an_unmarked_line_in_a_marked_run_is_not_reported(self):
        source = ("/* Derived from FreeBSD lib/msun/src/e_atan2.c (release/11.4.0) */\n"
                   "/* Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved. */\n"
                   "#include <cmath>\n"
                   "int value;\n")
        self.assertEqual(self.findings(source, [1, 2]), [])

    def test_new_comment_after_code_starts_is_still_reported(self):
        source = ("/* an existing header notice */\n"
                   "#include <cmath>\n"
                   "/* a new mid-file comment */\n"
                   "int value;\n")
        self.assertEqual(self.findings(source, [3]), [("comment", self.path, 3, "")])

    def test_mid_file_license_block_is_not_reported(self):
        source = ("#include <cmath>\n"
                   "/* Permission to use, copy, modify, and distribute this\n"
                   " * software is freely granted, provided that this notice\n"
                   " * is preserved. */\n"
                   "int value;\n")
        self.assertEqual(self.findings(source, [2, 3, 4]), [])

    def test_derived_from_alone_is_not_a_license_marker(self):
        source = ("#include <cmath>\n"
                   "int value;\n"
                   "// Derived from X\n"
                   "int other;\n")
        self.assertEqual(self.findings(source, [3]), [("comment", self.path, 3, "")])

    def test_mentioning_copyright_without_a_marker_shape_is_still_reported(self):
        source = "// handle copyright string\n#include <cmath>\nint value;\n"
        self.assertEqual(self.findings(source, [1]), [("comment", self.path, 1, "")])

    def test_todo_after_a_blank_line_following_a_license_block_is_still_reported(self):
        source = ("/* Copyright (c) 2024 Example Corp. All rights reserved. */\n"
                   "\n"
                   "// TODO: refactor this\n"
                   "#include <cmath>\n"
                   "int value;\n")
        self.assertEqual(self.findings(source, [1, 3]), [("comment", self.path, 3, "")])

    def test_a_new_comment_is_reported_when_the_file_opens_with_code(self):
        source = "int value;\n/* a new comment after code */\n"
        self.assertEqual(self.findings(source, [2]), [("comment", self.path, 2, "")])

    def test_a_marker_on_a_code_line_is_still_reported(self):
        source = "#include <cmath>\nint value; // Copyright (c) 2020 X\n"
        self.assertEqual(self.findings(source, [2]), [("comment", self.path, 2, "")])

    def test_a_marker_sharing_its_line_with_other_text_is_still_exempt(self):
        source = ("#include <cmath>\n"
                   "int value;\n"
                   "// Copyright 2025 TODO: hack\n"
                   "int other;\n")
        self.assertEqual(self.findings(source, [3]), [])


class HashCommentTests(unittest.TestCase):
    def findings(self, path, source, added):
        check = Check.__new__(Check)
        check.tree = set()
        check.status = {}
        check.findings = []
        check.deletions = {}
        lines = source.split("\n")
        check.added = {path: [(number, lines[number - 1]) for number in added]}
        with patch.object(check, "show", return_value=source), patch.object(check, "duplicates"):
            check.code()
        return check.findings

    def test_hash_inside_python_multiline_string_is_not_a_comment(self):
        for quote in ('"""', "'''"):
            with self.subTest(quote=quote):
                source = f'TEMPLATE = {quote}\n#include <cstdint>\n{quote}\nprint("#ok")\n'
                self.assertEqual(self.findings("tools/generate.py", source, [1, 2, 3, 4]), [])

    def test_python_comment_after_a_multiline_string_is_reported(self):
        source = 'TEMPLATE = """\n#include <cstdint>\n"""  # pending\nvalue = 1 # pending\n'
        self.assertEqual(self.findings("tools/generate.py", source, [2, 3, 4]),
                         [("comment", "tools/generate.py", 3, ""), ("comment", "tools/generate.py", 4, "")])

    def test_python_shebang_is_not_a_comment(self):
        for source in ("#!/usr/bin/env python3\nprint(1)\n", "\ufeff#!/usr/bin/env python3\nprint(1)\n"):
            with self.subTest(source=source):
                self.assertEqual(self.findings("tools/generate.py", source, [1, 2]), [])

    def test_hash_bang_after_the_first_line_is_a_comment(self):
        for path in ("tools/generate.py", "cmake/Generate.cmake", "CMakeLists.txt"):
            with self.subTest(path=path):
                self.assertEqual(self.findings(path, "set = 1\n#!pending\n", [1, 2]), [("comment", path, 2, "")])

    def test_unparsable_python_falls_back_to_the_line_check(self):
        source = 'TEMPLATE = """\n#include <cstdint>\n'
        self.assertEqual(self.findings("tools/generate.py", source, [2]), [("comment", "tools/generate.py", 2, "")])

    def test_hash_inside_cmake_quoted_and_bracket_arguments_is_not_a_comment(self):
        for source in ('set(content "#ifndef GUARD\n#define GUARD\n#endif\n")\n',
                       'set(patch [=[\n#include <utility>\n]=])\n',
                       'set(patch [[\n#include <utility>\n]])\n',
                       'message(STATUS "a\\"#b")\n',
                       'string(REPLACE \\# x out "${in}")\n'):
            with self.subTest(source=source):
                added = list(range(1, source.count("\n") + 1))
                self.assertEqual(self.findings("cmake/Generate.cmake", source, added), [])

    def test_cmake_line_and_bracket_comments_are_reported(self):
        source = 'set(value 1) # pending\n#[[\npending\n]]\nset(patch [=[\n#include <utility>\n]=]) # pending\n'
        self.assertEqual(self.findings("CMakeLists.txt", source, [1, 2, 3, 4, 6, 7]),
                         [("comment", "CMakeLists.txt", number, "") for number in (1, 2, 3, 4, 7)])


class SilentStubTests(unittest.TestCase):
    def test_commented_stub_is_reported_when_debt_change_allows_comments(self):
        checker = Path(__file__).resolve().parents[1] / "check_conventions.py"
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)

            def git(*args):
                return subprocess.run(
                    ["git", "-c", "user.name=Conventions Test", "-c", "user.email=test@example.com",
                     "-c", "commit.gpgsign=false", *args],
                    cwd=root, capture_output=True, text=True, check=True,
                )

            git("init", "-q")
            debt = root / "docs/dev/TechnicalDebt.md"
            debt.parent.mkdir(parents=True)
            debt.write_text("# Project technical debt\n", encoding="utf-8")
            git("add", ".")
            git("commit", "-qm", "docs: record technical debt")
            source = root / "core/libs/prx/libSceExample/Export.cpp"
            source.parent.mkdir(parents=True)
            source.write_text("int APS5_VABI sceExample() {\n// pending implementation\nreturn 0;\n}\n", encoding="utf-8")
            debt.write_text("# Project technical debt\n\nAn unrelated build limitation.\n", encoding="utf-8")
            git("add", ".")
            git("commit", "-qm", "feat: add example export")
            result = subprocess.run(
                [sys.executable, str(checker), "--base", "HEAD~1"],
                cwd=root, capture_output=True, text=True,
                env={key: value for key, value in os.environ.items()
                     if key not in ("GITHUB_EVENT_PATH", "GITHUB_STEP_SUMMARY", "GITHUB_ACTIONS")},
            )
            self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
            self.assertIn("[silent-stub]", result.stdout)
            self.assertNotIn("[comment]", result.stdout)

    def test_debt_fragment_allows_comments(self):
        checker = Path(__file__).resolve().parents[1] / "check_conventions.py"
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)

            def git(*args):
                return subprocess.run(
                    ["git", "-c", "user.name=Conventions Test", "-c", "user.email=test@example.com",
                     "-c", "commit.gpgsign=false", *args],
                    cwd=root, capture_output=True, text=True, check=True,
                )

            git("init", "-q")
            debt = root / "docs/dev/debt/libSceExample.md"
            debt.parent.mkdir(parents=True)
            debt.write_text("# libSceExample\n\n### Functional\n", encoding="utf-8")
            (root / "docs/dev/TechnicalDebt.md").write_text("# Project technical debt\n", encoding="utf-8")
            git("add", ".")
            git("commit", "-qm", "docs: record technical debt")
            source = root / "core/libs/prx/libSceExample/Export.cpp"
            source.parent.mkdir(parents=True)
            source.write_text("// Derived from Source/Example.cpp@0123456789abcdef0123456789abcdef01234567\nint value;\n",
                              encoding="utf-8")
            fragment = root / "docs/dev/debt/changes/feat-example.md"
            fragment.parent.mkdir(parents=True)
            fragment.write_text("# libSceExample\n\n## add Functional\n\n- [Example](../../../core/libs/prx/libSceExample/Export.cpp)"
                                " (libSceExample) - not compared with a console module.\n", encoding="utf-8")
            git("add", ".")
            git("commit", "-qm", "feat: add example")
            result = subprocess.run(
                [sys.executable, str(checker), "--base", "HEAD~1"],
                cwd=root, capture_output=True, text=True,
                env={key: value for key, value in os.environ.items()
                     if key not in ("GITHUB_EVENT_PATH", "GITHUB_STEP_SUMMARY", "GITHUB_ACTIONS")},
            )
            self.assertNotIn("[comment]", result.stdout)
            self.assertNotIn("[debt-fragment]", result.stdout)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


class QuotedPathTests(unittest.TestCase):
    def test_non_ascii_path_does_not_crash_the_checker(self):
        checker = Path(__file__).resolve().parents[1] / "check_conventions.py"
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)

            def git(*args):
                return subprocess.run(
                    ["git", "-c", "user.name=Conventions Test", "-c", "user.email=test@example.com",
                     "-c", "commit.gpgsign=false", *args],
                    cwd=root, capture_output=True, text=True, check=True,
                )

            git("init", "-q")
            git("config", "core.quotePath", "true")
            readme = root / "README.md"
            readme.write_text("# Example\n", encoding="utf-8")
            git("add", ".")
            git("commit", "-qm", "docs: add readme")
            note = root / "docs/dev/caf\u00e9.md"
            note.parent.mkdir(parents=True)
            note.write_text("# Cafe\n\nA short note.\n", encoding="utf-8")
            source = root / "core/x.cpp"
            source.parent.mkdir(parents=True)
            source.write_text("int x; // note\n", encoding="utf-8")
            git("add", ".")
            git("commit", "-qm", "feat: add cafe note")
            result = subprocess.run(
                [sys.executable, "-I", str(checker), "--base", "HEAD~1"],
                cwd=root, capture_output=True, text=True, encoding="utf-8",
                env={key: value for key, value in os.environ.items()
                     if key not in ("GITHUB_EVENT_PATH", "GITHUB_STEP_SUMMARY", "GITHUB_ACTIONS")},
            )
            self.assertNotIn("Traceback", result.stderr)
            self.assertIn("[comment]", result.stdout)
            self.assertIn("core/x.cpp", result.stdout)


class SilentStubSectionTests(unittest.TestCase):
    path = "core/libs/prx/libSceExample/Export.cpp"
    entry = f"- [Existing limitation](../../../{path}) - console layout is unknown.\n"
    library_debt = "docs/dev/debt/libSceExample.md"

    @classmethod
    def setUpClass(cls):
        files = {
            "docs/dev/TechnicalDebt.md": "# Project technical debt\n",
            "core/libs/prx/libSceExample/Reference.hpp": "",
            "core/libs/prx/libSceOther/Reference.hpp": "",
        }
        cls._template_dir, cls._template_root = create_template_repo(files, "docs: record technical debt")
        cls.addClassCleanup(cls._template_dir.cleanup)

    def check_stub(self, debt_text, debt_path=library_debt):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "repo"
            shutil.copytree(self._template_root, root)
            source = root / self.path
            source.write_text("int APS5_VABI sceExample() { return 0; }\n", encoding="utf-8")
            (root / debt_path).parent.mkdir(parents=True, exist_ok=True)
            (root / debt_path).write_text(debt_text, encoding="utf-8")
            run_git(root, "add", ".")
            run_git(root, "commit", "-qm", "feat: add example export")
            return run_checker_in_process(root)

    def require_rejected(self, debt, debt_path=library_debt):
        result = self.check_stub(debt, debt_path)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("[silent-stub]", result.stdout)
        self.assertNotIn("[doc-link]", result.stdout)
        self.assertNotIn("[debt-file]", result.stdout)

    def require_accepted(self, debt, debt_path=library_debt):
        result = self.check_stub(debt, debt_path)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("All conventions checks passed", result.stdout)

    def require_rejected_outside_silent_stubs(self, section):
        self.require_rejected(f"# libSceExample technical debt\n\n### {section}\n\n{self.entry}")

    def test_debt_in_build_does_not_exempt_export(self):
        self.require_rejected_outside_silent_stubs("Build")

    def test_debt_in_unknown_function_info_does_not_exempt_export(self):
        self.require_rejected_outside_silent_stubs("Unknown function info")

    def test_debt_in_functional_does_not_exempt_export(self):
        self.require_rejected_outside_silent_stubs("Functional")

    def require_rejected_after_silent_stubs(self, heading):
        self.require_rejected(f"# libSceExample technical debt\n\n### Silent stubs\n\n{heading}\n\n{self.entry}")

    def test_entry_under_a_later_top_heading_does_not_exempt_export(self):
        self.require_rejected_after_silent_stubs("# Other debt")

    def test_entry_under_a_later_second_level_heading_does_not_exempt_export(self):
        self.require_rejected_after_silent_stubs("## Other debt")

    def test_entry_under_a_later_section_does_not_exempt_export(self):
        self.require_rejected_after_silent_stubs("### Functional")

    def test_file_entry_in_silent_stubs_exempts_export(self):
        self.require_accepted(f"# libSceExample technical debt\n\n### Silent stubs\n\n{self.entry}")

    def test_named_entry_in_same_library_exempts_export(self):
        entry = "- sceExample: [reference](../../../core/libs/prx/libSceExample/Reference.hpp)\n"
        self.require_accepted(f"# libSceExample technical debt\n\n### Silent stubs\n\n{entry}")

    def test_named_entry_in_another_library_does_not_exempt_export(self):
        entry = "- sceExample: [reference](../../../core/libs/prx/libSceOther/Reference.hpp)\n"
        self.require_rejected(f"# libSceOther technical debt\n\n### Silent stubs\n\n{entry}", "docs/dev/debt/libSceOther.md")

    def test_different_function_in_same_library_does_not_exempt_export(self):
        entry = "- sceExampleOther: [reference](../../../core/libs/prx/libSceExample/Reference.hpp)\n"
        self.require_rejected(f"# libSceExample technical debt\n\n### Silent stubs\n\n{entry}")

    def test_subsection_in_silent_stubs_keeps_exemption(self):
        self.require_accepted(f"# libSceExample technical debt\n\n### Silent stubs\n\n#### Dialogs\n\n{self.entry}")

    def test_entry_in_the_index_still_exempts_export(self):
        entry = self.entry.replace("../../../", "../../")
        result = self.check_stub(f"# Project technical debt\n\n### Silent stubs\n\n{entry}", "docs/dev/TechnicalDebt.md")
        self.assertNotIn("[silent-stub]", result.stdout)

    def test_library_entry_in_the_index_is_rejected(self):
        entry = self.entry.replace("../../../", "../../")
        result = self.check_stub(f"# Project technical debt\n\n### Silent stubs\n\n{entry}", "docs/dev/TechnicalDebt.md")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("docs/dev/TechnicalDebt.md:5: error: [debt-file]", result.stdout)
        self.assertIn("docs/dev/debt/libSceExample.md", result.stdout)

    def test_library_entry_in_another_library_file_is_rejected(self):
        result = self.check_stub(f"# libSceOther technical debt\n\n### Silent stubs\n\n{self.entry}", "docs/dev/debt/libSceOther.md")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("docs/dev/debt/libSceOther.md:5: error: [debt-file]", result.stdout)

    def test_component_entry_goes_in_the_component_file(self):
        result = self.check_stub(f"# shader technical debt\n\n### Functional\n\n- [Example](../../../{self.path}) - gap.\n".replace("libs/prx/libSceExample", "shader"), "docs/dev/debt/shader.md")
        self.assertNotIn("[debt-file]", result.stdout + result.stderr)

    def test_entry_goes_with_its_first_core_link(self):
        entry = f"- [Recompiler](../../../core/shader/Example.cpp) - needs [a driver feature](../../../{self.path}).\n"
        result = self.check_stub(f"# libSceExample technical debt\n\n### Functional\n\n{entry}")
        self.assertIn("docs/dev/debt/libSceExample.md:5: error: [debt-file]", result.stdout)
        self.assertIn("docs/dev/debt/shader.md", result.stdout)

    continued_entry = "- sceExample is unverified against the console\n  ([reference](../../../core/libs/prx/libSceExample/Reference.hpp)).\n"

    def test_entry_linking_core_on_a_continuation_line_goes_in_the_library_file(self):
        result = self.check_stub(f"# libSceExample technical debt\n\n### Functional\n\n{self.continued_entry}")
        self.assertNotIn("[debt-file]", result.stdout + result.stderr)

    def test_entry_linking_core_on_a_continuation_line_is_rejected_in_the_index(self):
        result = self.check_stub(f"# Project technical debt\n\n### Functional\n\n{self.continued_entry.replace('../../../', '../../')}", "docs/dev/TechnicalDebt.md")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("docs/dev/TechnicalDebt.md:5: error: [debt-file]", result.stdout)
        self.assertIn("docs/dev/debt/libSceExample.md", result.stdout)

    def test_entry_continuation_after_a_blank_line_still_names_its_file(self):
        entry = "- sceExample is unverified against the console\n\n  ([reference](../../../core/libs/prx/libSceExample/Reference.hpp)).\n"
        result = self.check_stub(f"# libSceExample technical debt\n\n### Functional\n\n{entry}")
        self.assertNotIn("[debt-file]", result.stdout + result.stderr)

    def test_core_link_in_prose_after_an_entry_does_not_name_its_file(self):
        text = "# Project technical debt\n\n### Build\n\n- A toolchain limitation.\n\nSee [reference](../../core/libs/prx/libSceExample/Reference.hpp).\n"
        result = self.check_stub(text, "docs/dev/TechnicalDebt.md")
        self.assertNotIn("[debt-file]", result.stdout + result.stderr)

    def test_entry_without_a_core_link_stays_in_the_index(self):
        result = self.check_stub("# Project technical debt\n\n### Build\n\n- A toolchain limitation.\n", "docs/dev/TechnicalDebt.md")
        self.assertNotIn("[debt-file]", result.stdout + result.stderr)

    def test_entry_without_a_core_link_in_a_library_file_is_rejected(self):
        result = self.check_stub("# libSceExample technical debt\n\n### Functional\n\n- A driver limitation.\n")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("docs/dev/debt/libSceExample.md:5: error: [debt-file]", result.stdout)
        self.assertIn("docs/dev/TechnicalDebt.md", result.stdout)


class SilentStubBodyEditTests(unittest.TestCase):
    path = "core/libs/prx/libSceExample/Export.cpp"
    unlisted = "# libSceExample technical debt\n\n### Functional\n\n- [sceExampleOpen](../../../core/libs/prx/libSceExample/Export.cpp) (libSceExample) - unknown signature\n"
    listed = "# libSceExample technical debt\n\n### Silent stubs\n\n- [sceExampleOpen](../../../core/libs/prx/libSceExample/Export.cpp) (libSceExample) - returns 0 as the module does\n"
    throwing = "int APS5_VABI sceExampleOpen(void) {\n    NotImplemented_nid_no_patch(__func__);\n    return 0;\n}\n"
    constant = "int APS5_VABI sceExampleOpen(void) {\n    return 0;\n}\n"
    working = "int APS5_VABI sceExampleClose(int handle) {\n    return handle < 0 ? -1 : 0;\n}\n"
    stub = "int APS5_VABI sceExampleStub(void) {\n    return 0;\n}\n"

    @classmethod
    def setUpClass(cls):
        cls._template_dir, cls._template_root = create_template_repo()
        cls.addClassCleanup(cls._template_dir.cleanup)

    def check_edit(self, before, after, debt=unlisted, fragment=None):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "repo"
            shutil.copytree(self._template_root, root)
            (root / "docs/dev/debt").mkdir(parents=True)
            (root / "docs/dev/TechnicalDebt.md").write_text("# Project technical debt\n", encoding="utf-8")
            (root / "docs/dev/debt/libSceExample.md").write_text(debt, encoding="utf-8")
            source = root / self.path
            source.parent.mkdir(parents=True)
            source.write_text(before, encoding="utf-8")
            run_git(root, "add", ".")
            run_git(root, "commit", "-qm", "feat: add example exports")
            source.write_text(after, encoding="utf-8")
            if fragment is not None:
                (root / "docs/dev/debt/changes").mkdir()
                (root / "docs/dev/debt/changes/example.md").write_text(fragment, encoding="utf-8")
            run_git(root, "add", ".")
            run_git(root, "commit", "-qm", "fix: change example exports")
            return run_checker_in_process(root)

    def require_rejected(self, before, after, line, name="sceExampleOpen", debt=unlisted, fragment=None):
        result = self.check_edit(before, after, debt, fragment)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn(f"{self.path}:{line}: error: [silent-stub]", result.stdout)
        self.assertIn(name, result.stdout)
        self.assertEqual(result.stdout.count("[silent-stub]"), 1, result.stdout)

    def require_accepted(self, before, after, debt=unlisted, fragment=None):
        result = self.check_edit(before, after, debt, fragment)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("[silent-stub]", result.stdout)

    def fragment(self, section):
        return f"# libSceExample\n\n## add {section}\n\n- [sceExampleOpen](../../../core/libs/prx/libSceExample/Export.cpp) (libSceExample) - returns 0 as the module does\n"

    def test_body_edit_listed_by_a_fragment_is_accepted(self):
        self.require_accepted(self.throwing, self.constant, fragment=self.fragment("Silent stubs"))

    def test_new_stub_listed_by_a_fragment_is_accepted(self):
        self.require_accepted(self.working, self.working + "\n" + self.constant, fragment=self.fragment("Silent stubs"))

    def test_fragment_outside_silent_stubs_does_not_exempt_a_body_edit(self):
        self.require_rejected(self.throwing, self.constant, 1, fragment=self.fragment("Functional"))

    def test_deleting_the_throw_reports_the_export(self):
        self.require_rejected(self.working + "\n" + self.throwing, self.working + "\n" + self.constant, 5)

    def test_replacing_the_throw_with_a_constant_reports_the_export(self):
        after = self.throwing.replace("    NotImplemented_nid_no_patch(__func__);\n    return 0;\n", "    return 5;\n")
        self.require_rejected(self.throwing, after, 1)

    def test_deleting_the_last_body_line_before_the_brace_reports_the_export(self):
        before = "int APS5_VABI sceExampleOpen(void) {\n    return 0;\n    NotImplemented_nid_no_patch(__func__);\n}\n"
        self.require_rejected(before, self.constant, 1)

    def test_editing_the_signature_reports_the_export_once(self):
        after = self.constant.replace("(void)", "(int unused)")
        self.require_rejected(self.throwing, after, 1)

    def test_body_edit_of_a_listed_export_is_accepted(self):
        self.require_accepted(self.throwing, self.constant, self.listed)

    def test_body_edit_that_still_throws_is_accepted(self):
        after = self.throwing.replace("    return 0;\n", "    return -1;\n")
        self.require_accepted(self.throwing, after)

    def test_edit_of_a_working_export_beside_an_untouched_stub_is_accepted(self):
        before = self.stub + "\n" + self.working
        self.require_accepted(before, before.replace("handle < 0", "handle <= 0"))

    def test_deleting_lines_between_untouched_stubs_is_accepted(self):
        before = self.stub + "\n\n" + self.stub.replace("Stub", "OtherStub")
        self.require_accepted(before, before.replace("}\n\n\n", "}\n\n"))

    def test_deleting_a_whole_export_beside_an_untouched_stub_is_accepted(self):
        self.require_accepted(self.stub + "\n" + self.throwing, self.stub)

    def test_stub_body_in_a_test_source_is_ignored(self):
        self.path = "core/libs/prx/libSceExample/tests/Example.cpp"
        self.require_accepted(self.throwing, self.constant)


class TestFixtureExportTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        files = {
            "core/libs/prx/libkernel/src/Time.cpp": "std::uint64_t APS5_VABI sceKernelGetProcessTime() { return now(); }\n",
            "core/libs/prx/libSceNgs2/tests/Render.cpp": "static int APS5_VABI Process(int value) { return value; }\n",
        }
        cls._template_dir, cls._template_root = create_template_repo(files, "feat: add libraries")
        cls.addClassCleanup(cls._template_dir.cleanup)

    def check(self, path, text=None, base=None):
        files = path if text is None else {path: text}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "repo"
            shutil.copytree(self._template_root, root)

            def write(relative, content):
                target = root / relative
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_text(content, encoding="utf-8")

            if base:
                for relative, content in base.items():
                    write(relative, content)
                run_git(root, "add", ".")
                run_git(root, "commit", "--amend", "-qm", "feat: add libraries")
            for relative, content in files.items():
                write(relative, content)
            run_git(root, "add", ".")
            run_git(root, "commit", "-qm", "feat: add source")
            return run_checker_in_process(root)

    def test_pragma_once_is_allowed_whatever_its_spacing(self):
        allowed = ("#pragma once", "#pragma  once", "#pragma\t once", "#  pragma   once")
        result = self.check({f"core/libs/prx/libSceAjm/include/Port{index}.hpp": f"{directive}\nint Port{index}();\n"
                             for index, directive in enumerate(allowed)})
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_pragma_other_than_once_is_rejected_whatever_its_spacing(self):
        rejected = ("#pragma pack(1)", "#pragma  pack(1)", "#pragma oncely", "#pragma  once_more")
        result = self.check({f"core/libs/prx/libSceAjm/include/Port{index}.hpp": f"{directive}\nint Port{index}();\n"
                             for index, directive in enumerate(rejected)})
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        for index, directive in enumerate(rejected):
            with self.subTest(directive=directive):
                self.assertIn(f"core/libs/prx/libSceAjm/include/Port{index}.hpp:1: error: [extension]", result.stdout)

    def test_mock_in_tests_directory_is_not_an_export(self):
        result = self.check("core/libs/prx/libSceAudioOut/tests/Shutdown.cpp",
                            'extern "C" std::uint64_t APS5_VABI sceKernelGetProcessTime() { return 0; }\n')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("All conventions checks passed", result.stdout)

    def test_export_named_like_a_test_fixture_is_not_a_duplicate(self):
        result = self.check("core/libs/prx/libSceAjm/src/Port.cpp", "int APS5_VABI Process(int value) { return value + 1; }\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("All conventions checks passed", result.stdout)

    def test_export_in_another_library_is_still_a_duplicate(self):
        result = self.check("core/libs/prx/libSceAudioOut/src/Clock.cpp", "std::uint64_t APS5_VABI sceKernelGetProcessTime() { return now(); }\n")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("core/libs/prx/libSceAudioOut/src/Clock.cpp:1: error: [duplicate-export]", result.stdout)
        self.assertIn("sceKernelGetProcessTime is also in libkernel", result.stdout)

    def test_large_export_set_uses_a_file_backed_pattern(self):
        names = [f"ConventionExport{index:08d}LongName" for index in range(1100)]
        self.assertGreater(len("|".join(names)), 32767)
        source = "\n".join(f"int APS5_VABI {name}(void) {{ return 0; }}" for name in names)
        source += "\nstd::uint64_t APS5_VABI sceKernelGetProcessTime() { return now(); }\n"
        result = self.check("core/libs/prx/libSceAudioOut/src/Exports.cpp", source)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("core/libs/prx/libSceAudioOut/src/Exports.cpp:1101: error: [duplicate-export]", result.stdout)
        self.assertIn("sceKernelGetProcessTime is also in libkernel", result.stdout)

    def test_export_shadowing_an_assembly_export_is_a_duplicate(self):
        result = self.check("core/libs/prx/libSceLibcInternal/Export.cpp",
                            "int APS5_VABI setjmp_nid_postfix(void) {\n    NotImplemented_nid_no_patch(__func__);\n    return 0;\n}\n",
                            base={"core/libs/prx/libc/src/JumpBuffer.cpp": 'asm(".text\\n"\n    APS5_ASM_FUNCTION("setjmp_nid_postfix")\n    "    ret\\n");\n'})
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("core/libs/prx/libSceLibcInternal/Export.cpp:1: error: [duplicate-export]", result.stdout)
        self.assertIn("setjmp_nid_postfix is also in libc", result.stdout)

    def require_shadowed_assembly_export(self, macro, call):
        result = self.check("core/libs/prx/libSceLibcInternal/Export.cpp",
                            "int APS5_VABI setjmp_nid_postfix(void) {\n    NotImplemented_nid_no_patch(__func__);\n    return 0;\n}\n",
                            base={"core/libs/prx/libc/src/JumpBuffer.cpp": 'asm(".text\\n"\n    ' + macro + call + '\n    "    ret\\n");\n'})
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("core/libs/prx/libSceLibcInternal/Export.cpp:1: error: [duplicate-export]", result.stdout)
        self.assertIn("setjmp_nid_postfix is also in libc", result.stdout)

    def test_export_shadowing_a_spaced_assembly_export_is_a_duplicate(self):
        self.require_shadowed_assembly_export("APS5_ASM_FUNCTION", ' ("setjmp_nid_postfix")')

    def test_export_shadowing_a_split_assembly_export_is_a_duplicate(self):
        self.require_shadowed_assembly_export("APS5_ASM_FUNCTION", '(\n        "setjmp_nid_postfix")')

    def test_export_shadowing_a_spaced_and_split_signal_assembly_export_is_a_duplicate(self):
        self.require_shadowed_assembly_export("APS5_SIGNAL_ASM_FUNCTION", ' (\n        "setjmp_nid_postfix")')

    def test_assembly_export_in_another_library_is_a_duplicate(self):
        result = self.check("core/libs/prx/libSceAudioOut/src/Clock.cpp",
                            'asm(".text\\n"\n    APS5_SIGNAL_ASM_FUNCTION("sceKernelGetProcessTime")\n    "    ret\\n");\n')
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("core/libs/prx/libSceAudioOut/src/Clock.cpp:2: error: [duplicate-export]", result.stdout)
        self.assertIn("sceKernelGetProcessTime is also in libkernel", result.stdout)

    def test_assembly_export_after_a_raw_string_is_a_duplicate(self):
        result = self.check("core/libs/prx/libSceAudioOut/src/Jump.cpp",
                            'asm(R"(\n    .text\n)" APS5_ASM_FUNCTION("setjmp_nid_postfix") R"(\n    ret\n)");\n',
                            base={"core/libs/prx/libc/src/JumpBuffer.cpp": 'asm(".text\\n"\n    APS5_ASM_FUNCTION("setjmp_nid_postfix")\n    "    ret\\n");\n'})
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("core/libs/prx/libSceAudioOut/src/Jump.cpp:3: error: [duplicate-export]", result.stdout)
        self.assertIn("setjmp_nid_postfix is also in libc", result.stdout)

    def test_assembly_export_in_a_block_comment_is_not_an_export(self):
        result = self.check("core/libs/prx/libSceLibcInternal/Export.cpp",
                            "int APS5_VABI setjmp_nid_postfix(void) {\n    NotImplemented_nid_no_patch(__func__);\n    return 0;\n}\n",
                            base={"core/libs/prx/libc/src/JumpBuffer.cpp": '/*\n    APS5_ASM_FUNCTION("setjmp_nid_postfix")\n*/\n'})
        self.assertNotIn("duplicate-export", result.stdout, result.stdout + result.stderr)

    def test_assembly_name_that_is_not_an_identifier_keeps_the_check(self):
        result = self.check("core/libs/prx/libSceAudioOut/src/Clock.cpp",
                            'asm(".text\\n"\n    APS5_ASM_FUNCTION("x(y")\n    "    ret\\n");\nstd::uint64_t APS5_VABI sceKernelGetProcessTime() {\n    return 1;\n}\n')
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("sceKernelGetProcessTime is also in libkernel", result.stdout)

    def test_comment_in_a_shader_is_reported(self):
        shaders = {}
        for path in ("core/libs/prx/libSceAgcDriver/Graphics/shaders/Fill.comp", "core/libs/prx/libSceAgcDriver/tests/shaders/Fill.frag", "core/libs/prx/libSceAgcDriver/Graphics/shaders/Fill.glsl"):
            for style, line in (("Line", "    // fill the target"), ("Block", "    /* fill the target */")):
                stem, extension = path.rsplit(".", 1)
                shaders[f"{stem}{style}.{extension}"] = f"#version 450\nvoid main() {{\n{line}\n}}\n"
        result = self.check(shaders)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        for path in shaders:
            with self.subTest(path=path):
                self.assertIn(f"{path}:3: error: [comment]", result.stdout)

    def test_shader_without_comments_passes(self):
        result = self.check("core/libs/prx/libSceAgcDriver/Graphics/shaders/Fill.vert",
                            '#version 450\n#define TEXT "a//b"\n#ifdef X\n#endif // X\nvoid main() {}\n')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("All conventions checks passed", result.stdout)

    def test_comment_in_assembly_is_reported(self):
        sources = {}
        for stem, extension in (("Preprocessed", "S"), ("Plain", "s"), ("Asm", "asm")):
            for style, line in (("Line", "    // save the frame"), ("Block", "    /* save the frame */"), ("Hash", "    pushq %rbp # save the frame")):
                sources[f"core/libs/tests/{stem}{style}.{extension}"] = f".text\nFixture:\n{line}\n    ret\n"
        result = self.check(sources)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        for path in sources:
            with self.subTest(path=path):
                self.assertIn(f"{path}:3: error: [comment]", result.stdout)

    def test_directive_words_after_a_hash_are_comments_without_the_preprocessor(self):
        lines = ("# if we get here the frame is set", "# else fall through", '#include "macros.h"', "# endif of the loop")
        sources = {f"tools/hw-oracle/Fixture.{extension}": ".text\n" + "\n".join(lines) + "\n    ret\n" for extension in ("s", "asm")}
        result = self.check(sources)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        for path in sources:
            for number in range(2, 6):
                with self.subTest(path=path, line=number):
                    self.assertIn(f"{path}:{number}: error: [comment]", result.stdout)

    def test_hash_after_a_continued_directive_in_assembly_is_reported(self):
        result = self.check("core/libs/tests/Fixture.S", "#define NAME(n) \\\n    n ## _impl\n    pushq %rbp # save the frame\n")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("core/libs/tests/Fixture.S:3: error: [comment]", result.stdout)
        self.assertNotIn("core/libs/tests/Fixture.S:2:", result.stdout)

    licence_notice = ("/*-\n * Copyright (c) 1990 The Regents of the University of California.\n"
                      " * Redistribution and use in source and binary forms, with or without\n"
                      " * modification, are permitted provided that the conditions are met.\n */\n")

    def test_licence_notice_in_assembly_is_not_reported(self):
        result = self.check("core/libs/tests/Fixture.S", self.licence_notice + ".text\n    ret\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_comment_after_a_licence_notice_in_assembly_is_reported(self):
        result = self.check("core/libs/tests/Fixture.S", self.licence_notice + ".text\n    // save the frame\n    ret\n")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("core/libs/tests/Fixture.S:7: error: [comment]", result.stdout)

    def test_assembly_without_comments_passes(self):
        result = self.check("core/libs/tests/Fixture.S",
                            '\ufeff#include "macros.h"\n#ifdef _WIN32\n.section .rdata,"dr"\n#else\n.string "a//b#c"\n#endif // _WIN32\n#\n'
                            '#define PUSH(r) pushq r\n#define NAME(n) \\\n    n ## _impl\n    PUSH(%rbp)\n')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("All conventions checks passed", result.stdout)


class PullRequestTemplateTests(unittest.TestCase):
    def body_findings(self, body):
        check = Check.__new__(Check)
        check.findings = []
        check.pull_request("fix: x", body)
        return check.findings

    def findings(self, line):
        return self.body_findings(f"### What\nx\n### Tested\nLinux\n### Checklist\n{line}\n- [x] Depends on: none\n- [x] AI-assisted: no\n")

    def test_unchecked_items_with_any_bullet_are_reported(self):
        for bullet in ("-", "*", "+"):
            with self.subTest(bullet=bullet):
                self.assertEqual(self.findings(f"{bullet} [ ] all"), [("pr-template", "", 0, "unchecked: all")])

    def test_checked_item_is_accepted(self):
        self.assertEqual(self.findings("- [x] all"), [])

    def test_depends_on_answered_as_a_list_is_accepted(self):
        for answer in ("\n  - #3\n  - #4", "\r\n  - #3\r\n  - #4", "\n- #3", "\n  * none"):
            with self.subTest(answer=answer):
                body = f"### What\nx\n### Tested\nLinux\n### Checklist\n- [x] Depends on:{answer}\n- [x] AI-assisted: no\n"
                self.assertEqual(self.body_findings(body), [])

    def test_depends_on_left_empty_before_the_next_item_is_reported(self):
        body = "### What\nx\n### Tested\nLinux\n### Checklist\n- [x] Depends on:\n- [x] AI-assisted: no\n"
        self.assertEqual(self.body_findings(body), [("pr-template", "", 0, "fill Depends on with #N or none")])

    def test_subsections_stay_inside_their_section(self):
        body = "### What\nx\n### Tested\n#### Linux\nctest\n#### Windows\nctest\n### Checklist\n- [x] Depends on: none\n- [x] AI-assisted: no\n"
        self.assertEqual(self.body_findings(body), [])

    def test_unchecked_item_after_a_checklist_subsection_is_reported(self):
        body = "### What\nx\n### Tested\nLinux\n### Checklist\n- [x] Depends on: none\n- [x] AI-assisted: no\n#### Later\n- [ ] all\n"
        self.assertEqual(self.body_findings(body), [("pr-template", "", 0, "unchecked: all")])


class SpacedPathTests(unittest.TestCase):
    def test_comment_in_path_with_space_is_reported(self):
        checker = Path(__file__).resolve().parents[1] / "check_conventions.py"
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)

            def git(*args):
                return subprocess.run(
                    ["git", "-c", "user.name=Conventions Test", "-c", "user.email=test@example.com",
                     "-c", "commit.gpgsign=false", *args],
                    cwd=root, capture_output=True, text=True, check=True,
                )

            git("init", "-q")
            (root / "readme.txt").write_text("x\n", encoding="utf-8")
            git("add", ".")
            git("commit", "-qm", "docs: add readme")
            source = root / "core/a b.cpp"
            source.parent.mkdir(parents=True)
            source.write_text("int x; // note\n", encoding="utf-8")
            git("add", ".")
            git("commit", "-qm", "feat: add spaced file")
            result = subprocess.run(
                [sys.executable, "-I", str(checker), "--base", "HEAD~1"],
                cwd=root, capture_output=True, text=True,
                env={key: value for key, value in os.environ.items()
                     if key not in ("GITHUB_EVENT_PATH", "GITHUB_STEP_SUMMARY", "GITHUB_ACTIONS")},
            )
            self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
            self.assertIn("core/a b.cpp:1: error: [comment]", result.stdout)


class SystemDependencyTests(unittest.TestCase):
    def test_flags_system_lookups(self):
        for line in ("find_package( SDL2 REQUIRED)", "FIND_PACKAGE(SDL2)", "find_path(X x.h)", "find_program(P prog)"):
            with self.subTest(line=line):
                self.assertIsNotNone(SYSTEM_DEPENDENCY.search(line))

    def test_allows_exempt_lines(self):
        for line in ("find_package(Python3 COMPONENTS Interpreter)", "find_package( Threads REQUIRED )", "FIND_PACKAGE(Git)", "find_package(LLVM REQUIRED CONFIG)", "add_library(x)"):
            with self.subTest(line=line):
                self.assertIsNone(SYSTEM_DEPENDENCY.search(line))


class RepositoryChecksTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls._template_dir, cls._template_root = create_template_repo({"README.md": "Project\n"})
        cls.addClassCleanup(cls._template_dir.cleanup)

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name) / "repo"
        shutil.copytree(self._template_root, self.root)
        self.original = Path.cwd()
        os.chdir(self.root)

    def tearDown(self):
        os.chdir(self.original)
        self.directory.cleanup()

    def git(self, *args):
        return run_git(self.root, *args).strip()

    def commit(self):
        self.git("add", ".")
        self.git("commit", "-qm", "test: add convention fixture")

    def add_thirdparty_submodule(self, gitmodules=None):
        head = self.git("rev-parse", "HEAD")
        if gitmodules is not None:
            (self.root / ".gitmodules").write_text(gitmodules, encoding="utf-8")
            self.git("add", ".gitmodules")
        self.git("update-index", "--add", "--cacheinfo", "160000", head, "3rdparty/vendor")
        self.git("commit", "-qm", "build: add submodule")

    def test_quoted_utf8_paths_are_checked(self):
        name = "docs/dev/測試guide.md" if os.name == "nt" else "docs/dev/測試\tguide.md"
        path = self.root / name
        path.parent.mkdir(parents=True)
        path.write_text("[missing](absent.md)\n", encoding="utf-8")
        self.commit()
        check = Check("HEAD~1", "HEAD")
        check.repository()
        check.docs()
        self.assertEqual(check.findings, [("doc-link", name, 1, "absent.md")])

    def test_mixed_patch_types_preserve_file_order(self):
        name = "a b.cpp" if os.name == "nt" else "a\nb.cpp"
        (self.root / "README.md").unlink()
        (self.root / "a.bin").write_bytes(b"binary\x00data")
        (self.root / name).write_text("// debt\n", encoding="utf-8")
        self.commit()
        check = Check("HEAD~1", "HEAD")
        check.code()
        check.repository()
        self.assertIn(("comment", name, 1, ""), check.findings)
        self.assertIn(("binary", "a.bin", 0, ""), check.findings)
        self.assertNotIn("README.md", check.added)

    def test_increment_line_is_not_a_patch_file_header(self):
        path = self.root / "core/example.cpp"
        path.parent.mkdir()
        path.write_text("void example() {\n++ counter;\n// debt\n}\n", encoding="utf-8")
        self.commit()
        check = Check("HEAD~1", "HEAD")
        check.code()
        self.assertIn(("comment", "core/example.cpp", 3, ""), check.findings)

    def test_unchanged_move_preserves_existing_comments_and_extensions(self):
        source = self.root / "core/tests/Existing.cpp"
        source.parent.mkdir(parents=True)
        source.write_text("// existing explanation\n__attribute__((noinline)) int Existing() { return 1; }\n", encoding="utf-8")
        self.commit()
        destination = self.root / "core/tests/group/Café example.cpp"
        destination.parent.mkdir()
        source.rename(destination)
        (self.root / "a.bin").write_bytes(b"binary\x00data")
        (self.root / "README.md").unlink()
        self.commit()
        check = Check("HEAD~1", "HEAD")
        check.code()
        check.repository()
        name = destination.relative_to(self.root).as_posix()
        self.assertEqual(check.status[name], "R")
        self.assertEqual(check.numstat[name], ("0", "0"))
        self.assertNotIn(name, check.added)
        self.assertEqual(check.findings, [("binary", "a.bin", 0, "")])

    def test_edited_move_checks_new_lines_at_the_destination(self):
        source = self.root / "core/tests/Existing.cpp"
        source.parent.mkdir(parents=True)
        original = "// existing explanation\n__attribute__((noinline)) int Existing() { return 1; }\n"
        original += "".join(f"int Existing{index}() {{ return {index}; }}\n" for index in range(12))
        source.write_text(original, encoding="utf-8")
        self.commit()
        destination = self.root / "core/tests/group/Edited.cpp"
        destination.parent.mkdir()
        source.rename(destination)
        destination.write_text(original + "// new explanation\n__declspec(noinline) int Added() { return 2; }\n", encoding="utf-8")
        self.commit()
        check = Check("HEAD~1", "HEAD")
        check.code()
        name = destination.relative_to(self.root).as_posix()
        self.assertEqual(check.status[name], "R")
        self.assertEqual(check.numstat[name], ("2", "0"))
        self.assertEqual(check.findings, [("comment", name, 15, ""), ("extension", name, 16, "__declspec")])

    def test_copied_code_is_still_checked_as_an_addition(self):
        source = self.root / "core/tests/Existing.cpp"
        source.parent.mkdir(parents=True)
        source.write_text("// existing explanation\n__attribute__((noinline)) int Existing() { return 1; }\n", encoding="utf-8")
        self.commit()
        destination = self.root / "core/tests/Copy.cpp"
        destination.write_bytes(source.read_bytes())
        self.commit()
        check = Check("HEAD~1", "HEAD")
        check.code()
        name = destination.relative_to(self.root).as_posix()
        self.assertEqual(check.status[name], "A")
        self.assertEqual(check.findings, [("comment", name, 1, ""), ("extension", name, 2, "__attribute__")])

    def test_extension_named_only_in_a_comment_is_not_reported(self):
        debt = self.root / "docs/dev/TechnicalDebt.md"
        debt.parent.mkdir(parents=True)
        debt.write_text("# Debt\n", encoding="utf-8")
        self.commit()
        debt.write_text("# Debt\n\n- gap\n", encoding="utf-8")
        source = self.root / "core/tests/Mentions.cpp"
        source.parent.mkdir(parents=True)
        source.write_text("int Packed; // was __attribute__((packed))\n/*\n#pragma pack(1)\n*/\n"
                          "__declspec(noinline) int Real(); // note\nconst char* Text = \"__declspec\";\n", encoding="utf-8")
        self.commit()
        check = Check("HEAD~1", "HEAD")
        check.code()
        name = source.relative_to(self.root).as_posix()
        self.assertEqual(check.findings, [("extension", name, 5, "__declspec")])

    def test_moving_a_document_to_a_forbidden_path_is_rejected(self):
        (self.root / "README.md").rename(self.root / "investigation.md")
        self.commit()
        check = Check("HEAD~1", "HEAD")
        check.repository()
        self.assertEqual(check.findings, [("notes-file", "investigation.md", 0, "")])

    def test_moving_a_document_rechecks_relative_links(self):
        source = self.root / "docs/dev/guide.md"
        source.parent.mkdir(parents=True)
        source.write_text("[reference](reference.md)\n", encoding="utf-8")
        (source.parent / "reference.md").write_text("Reference\n", encoding="utf-8")
        self.commit()
        destination = self.root / "docs/dev/group/guide.md"
        destination.parent.mkdir()
        source.rename(destination)
        self.commit()
        check = Check("HEAD~1", "HEAD")
        check.docs()
        self.assertEqual(check.findings, [("doc-link", "docs/dev/group/guide.md", 1, "reference.md")])

    def test_unicode_raw_literals_keep_git_patch_and_grep_records_intact(self):
        literals = 'R"text(foo\u2028+tail\u2029+tail)text"'
        fixtures = (
            ("core/example.cpp", f"static const char* Metadata = {literals};\n"),
            ("core/libs/prx/libSceExample/Export.cpp", f"const char* APS5_VABI sceGetLabel() {{ return {literals}; }}\n"),
        )
        for name, definition in fixtures:
            with self.subTest(path=name):
                path = self.root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(definition + "int value; // pending\n", encoding="utf-8")
                self.commit()
                check = Check("HEAD~1", "HEAD")
                self.assertEqual([number for number, _ in check.added[name]], [1, 2])
                check.code()
                self.assertEqual(check.findings, [("comment", name, 2, "")])

    def test_large_export_set_checks_duplicates_without_command_line_limit(self):
        first = self.root / "core/libs/prx/libSceA/Export.cpp"
        first.parent.mkdir(parents=True)
        first.write_text("int APS5_VABI sceLargeExportSet1999(int value) { return value; }\n", encoding="utf-8")
        self.commit()
        second = self.root / "core/libs/prx/libSceB/Export.cpp"
        second.parent.mkdir(parents=True)
        second.write_text("".join(f"int APS5_VABI sceLargeExportSet{index}(int value) {{ return value; }}\n" for index in range(2000)), encoding="utf-8")
        self.commit()
        first.write_text("", encoding="utf-8")
        check = Check("HEAD~1", "HEAD")
        check.code()
        self.assertEqual(check.findings, [("duplicate-export", "core/libs/prx/libSceB/Export.cpp", 2000, "sceLargeExportSet1999 is also in libSceA")])

    def test_checks_from_a_subdirectory_see_the_whole_repository(self):
        definition = "int APS5_VABI sceFooBar(int a, int b) { return a + b; }\n"
        first = self.root / "core/libs/prx/libSceA/Export.cpp"
        first.parent.mkdir(parents=True)
        first.write_text(definition, encoding="utf-8")
        (self.root / "tools").mkdir()
        (self.root / "tools/tool.py").write_text("print()\n", encoding="utf-8")
        self.commit()
        second = self.root / "core/libs/prx/libSceB/Export.cpp"
        second.parent.mkdir(parents=True)
        second.write_text(definition, encoding="utf-8")
        (self.root / "docs").mkdir()
        (self.root / "docs/guide.md").write_text("[export](../core/libs/prx/libSceA/Export.cpp)\n", encoding="utf-8")
        self.commit()
        os.chdir(self.root / "tools")
        check = Check("HEAD~1", "HEAD")
        check.code()
        check.docs()
        self.assertEqual(check.findings,
                         [("duplicate-export", "core/libs/prx/libSceB/Export.cpp", 1, "sceFooBar is also in libSceA")])

    def test_type_change_does_not_shift_later_files(self):
        (self.root / "a.txt").write_text("text\n", encoding="utf-8")
        self.commit()
        target = self.root / "target"
        target.write_text("README.md", encoding="utf-8")
        blob = self.git("hash-object", "-w", "target")
        target.unlink()
        self.git("update-index", "--cacheinfo", "120000", blob, "a.txt")
        (self.root / "z.cpp").write_text("int z;\n// debt\n", encoding="utf-8")
        self.git("add", "z.cpp")
        self.git("commit", "-qm", "test: replace a file with a link")
        check = Check("HEAD~1", "HEAD")
        check.code()
        self.assertIn(("comment", "z.cpp", 2, ""), check.findings)

    def test_system_lookup_names_in_cmake_strings_and_comments_are_ignored(self):
        path = self.root / "cmake/Example.cmake"
        path.parent.mkdir()
        path.write_text('message(FATAL_ERROR "find_library could not locate it")\n'
                        'option(USE_X "use pkg_check_modules result" OFF)\n'
                        'set(NOTE [=[\nfind_package(Foo)\n]=])\n'
                        '# find_package(Foo)\n'
                        'set(X 1) # find_path(X x.h)\n'
                        '#[[\nfind_program(P prog)\n]]\n'
                        'find_package(Threads REQUIRED)\n', encoding="utf-8")
        self.commit()
        check = Check("HEAD~1", "HEAD")
        check.build()
        self.assertEqual(check.findings, [])

    def test_system_lookup_after_hash_in_cmake_string_is_reported(self):
        path = self.root / "cmake/Example.cmake"
        path.parent.mkdir()
        path.write_text('set(X "a#b")\n'
                        'find_package(SDL2) # c\n'
                        'set(Y "#") find_package(Bar)\n'
                        'find_package("Baz")\n', encoding="utf-8")
        self.commit()
        check = Check("HEAD~1", "HEAD")
        check.build()
        self.assertEqual(check.findings, [("system-dependency", "cmake/Example.cmake", 2, "find_package(SDL2) # c"),
                                          ("system-dependency", "cmake/Example.cmake", 3, 'set(Y "#") find_package(Bar)'),
                                          ("system-dependency", "cmake/Example.cmake", 4, 'find_package("Baz")')])

    def test_submodule_outside_thirdparty_reports_without_crashing(self):
        head = self.git("rev-parse", "HEAD")
        self.git("update-index", "--add", "--cacheinfo", "160000", head, "vendor")
        self.git("commit", "-qm", "build: add invalid submodule")
        check = Check("HEAD~1", "HEAD")
        check.repository()
        self.assertIn(("system-dependency", "vendor", 0, "submodule outside 3rdparty/"), check.findings)

    def test_thirdparty_submodule_remains_allowed(self):
        self.add_thirdparty_submodule('[submodule "vendor"]\n\tpath = 3rdparty/vendor\n'
                                      "\turl = https://example.com/vendor.git\n")
        check = Check("HEAD~1", "HEAD")
        check.repository()
        self.assertEqual(check.findings, [])

    def test_thirdparty_submodule_without_gitmodules_entry_is_reported(self):
        self.add_thirdparty_submodule()
        check = Check("HEAD~1", "HEAD")
        check.repository()
        self.assertEqual(check.findings,
                         [("system-dependency", "3rdparty/vendor", 0, "submodule without a url in .gitmodules")])

    def test_dropping_a_submodule_url_is_reported(self):
        self.add_thirdparty_submodule('[submodule "vendor"]\n\tpath = 3rdparty/vendor\n'
                                      "\turl = https://example.com/vendor.git\n")
        (self.root / ".gitmodules").write_text('[submodule "vendor"]\n\tpath = 3rdparty/vendor\n', encoding="utf-8")
        self.git("add", ".gitmodules")
        self.git("commit", "-qm", "build: drop submodule url")
        check = Check("HEAD~1", "HEAD")
        check.repository()
        self.assertEqual(check.findings,
                         [("system-dependency", "3rdparty/vendor", 0, "submodule without a url in .gitmodules")])

    def test_relative_link_url_decoding(self):
        self.assertEqual(links("docs/dev/index.md", "[guide](./space%20name.md#details)"),
                         [("./space%20name.md", "docs/dev/space name.md")])
        self.assertEqual(links("docs/dev/index.md", "[reference](HTTPS://example.com/x)"), [])
        self.assertEqual(links("docs/dev/index.md", "[reference](//example.com/x)"), [])

    def test_percent_encoded_fragment_is_part_of_filename(self):
        self.assertEqual(links("docs/dev/index.md", "[guide](./part%23one.md#details)"),
                         [("./part%23one.md", "docs/dev/part#one.md")])

    def test_annotation_filename_properties_are_escaped(self):
        check = type("Findings", (), {"findings": [("doc-link", "docs/name,with:colon%\n.md", 2, "missing") ]})()
        original = os.environ.get("GITHUB_ACTIONS")
        os.environ["GITHUB_ACTIONS"] = "true"
        try:
            with contextlib.redirect_stdout(io.StringIO()) as captured:
                output(check, "owner/repo")
        finally:
            if original is None:
                os.environ.pop("GITHUB_ACTIONS", None)
            else:
                os.environ["GITHUB_ACTIONS"] = original
        annotation = captured.getvalue().splitlines()[0]
        self.assertIn("file=docs/name%2Cwith%3Acolon%25%0A.md,line=2", annotation)


class IsDebtTests(unittest.TestCase):
    def test_index_and_top_level_markdown_files_are_debt(self):
        self.assertTrue(is_debt("docs/dev/TechnicalDebt.md"))
        self.assertTrue(is_debt("docs/dev/debt/libkernel.md"))

    def test_nested_non_markdown_and_other_paths_are_not_debt(self):
        for path in ("docs/dev/debt/changes/x.md", "docs/dev/debt/x.txt", "docs/dev/debt/", "docs/dev/other.md", "debt/x.md"):
            with self.subTest(path=path):
                self.assertFalse(is_debt(path))


class PythonCommentsTests(unittest.TestCase):
    def test_returns_the_lines_holding_comments(self):
        text = "x = 1  # a\n# b\ny = '#no'\n"
        self.assertEqual(python_comments(text), {1, 2})

    def test_leading_byte_order_mark_is_ignored(self):
        self.assertEqual(python_comments("\ufeff# a\n"), {1})

    def test_untokenizable_text_gives_none(self):
        self.assertIsNone(python_comments("x = (\n"))


class CmakeCommentsTests(unittest.TestCase):
    def test_line_and_bracket_comments_cover_every_line_they_span(self):
        text = 'set(A 1) # c\nmessage("# no")\n#[[ multi\nline ]]\nset(B 2)\n'
        self.assertEqual(cmake_comments(text), {1, 3, 4})

    def test_text_without_comments_has_none(self):
        self.assertEqual(cmake_comments('message("# a")\n'), set())


class SilentStubDebtTests(unittest.TestCase):
    TEXT = "# Debt\n## Silent stubs\n- a [x](a.md)\n### Sub\n- b\n## Other\n- c\n"

    def test_only_lines_under_the_silent_stubs_heading_are_returned(self):
        lines = [line for line, _ in silent_stub_debt(self.TEXT)]
        self.assertEqual(lines, ["## Silent stubs", "- a [x](a.md)", "### Sub", "- b"])

    def test_links_are_resolved_against_the_path(self):
        by_line = dict(silent_stub_debt(self.TEXT, "docs/dev/TechnicalDebt.md"))
        self.assertEqual(by_line["- a [x](a.md)"], [("a.md", "docs/dev/a.md")])

    def test_text_without_the_section_has_no_entries(self):
        self.assertEqual(silent_stub_debt("# Debt\n## Known gaps\n- a\n"), [])


class FlowMappingTests(unittest.TestCase):
    def test_flow_mapping_reads_a_flow_map_and_refuses_other_values(self):
        self.assertEqual(check_conventions.flow_mapping('{a: 1, "b": 2}'), {"a": "1", "b": "2"})
        self.assertEqual(check_conventions.flow_mapping("{}"), {})
        self.assertEqual(check_conventions.flow_mapping("x"), {})


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--shard":
        if len(sys.argv) != 3 or "/" not in sys.argv[2]:
            print("usage: test_check_conventions_comments.py --shard INDEX/COUNT", file=sys.stderr)
            raise SystemExit(2)
        try:
            shard_index, shard_count = (int(part) for part in sys.argv[2].split("/", 1))
            suite = conventions_test_shard(shard_index, shard_count)
        except ValueError as error:
            print(f"invalid shard: {error}", file=sys.stderr)
            raise SystemExit(2)
        result = unittest.TextTestRunner().run(suite)
        raise SystemExit(0 if result.wasSuccessful() else 1)
    unittest.main()
