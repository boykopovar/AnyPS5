import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from check_conventions import Check, cmake_code, cmake_comments, cpp_text, python_comments

SOURCE = "core/libs/prx/libSceExample/src/Example.cpp"


class CppMaskingTests(unittest.TestCase):
    def test_masks_comments_and_keeps_the_line_layout(self):
        text = "int x = 1; // note\n/* block\n comment */ int y = 2;\n"
        masked = cpp_text(text)
        self.assertEqual(len(masked), len(text))
        self.assertEqual([index for index, ch in enumerate(masked) if ch == "\n"],
                         [index for index, ch in enumerate(text) if ch == "\n"])
        self.assertNotIn("note", masked)
        self.assertNotIn("block", masked)
        self.assertIn("int x = 1;", masked)
        self.assertIn("int y = 2;", masked)

    def test_keeps_comment_markers_inside_a_string(self):
        masked = cpp_text('const char* url = "http://host/a/*b*/"; int after = 1;')
        self.assertNotIn("http", masked)
        self.assertNotIn("/*", masked)
        self.assertIn("int after = 1;", masked)

    def test_keeps_an_escaped_quote_inside_a_string(self):
        masked = cpp_text('const char* s = "a\\"//b"; int after = 1;')
        self.assertNotIn("//", masked)
        self.assertIn("int after = 1;", masked)

    def test_keeps_a_quote_inside_a_char_literal(self):
        masked = cpp_text("char q = '\"'; // note\nint after = 1;")
        self.assertNotIn("note", masked)
        self.assertIn("int after = 1;", masked)

    def test_keeps_digit_separators_in_numbers(self):
        text = "int n = 1'000'000;\nauto l = 4'000;\n"
        self.assertEqual(cpp_text(text), text)

    def test_masks_a_raw_string(self):
        masked = cpp_text('const char* r = R"x(a // not a comment "q")x"; int after = 1;')
        self.assertNotIn("not a comment", masked)
        self.assertIn("int after = 1;", masked)

    def test_keeps_comment_text_when_asked(self):
        text = '// note\nconst char* s = "//";\n'
        masked = cpp_text(text, preserve_comments=True)
        self.assertIn("// note", masked)
        self.assertNotIn('"//"', masked)
        self.assertEqual(len(masked), len(text))


class CMakeMaskingTests(unittest.TestCase):
    def test_comments_reports_comment_lines_only(self):
        text = '# first\nset(A "x#y") # second\nmessage(STATUS "ok")\n'
        self.assertEqual(cmake_comments(text), {1, 2})

    def test_comments_reports_every_line_of_a_bracket_comment(self):
        text = '#[[ block\n middle\n end ]]\nmessage(STATUS "ok")\n'
        self.assertEqual(cmake_comments(text), {1, 2, 3})

    def test_code_blanks_comments_strings_and_keeps_the_line_layout(self):
        text = '# first\nset(A "x#y") # second\n'
        masked = cmake_code(text)
        self.assertEqual(len(masked), len(text))
        self.assertEqual([index for index, ch in enumerate(masked) if ch == "\n"],
                         [index for index, ch in enumerate(text) if ch == "\n"])
        self.assertNotIn("first", masked)
        self.assertNotIn("second", masked)
        self.assertNotIn("x#y", masked)
        self.assertIn("set(A", masked)


class PythonCommentTests(unittest.TestCase):
    def test_comments_skips_a_hash_inside_a_string(self):
        text = '# first\nvalue = "# second"\n# third\n'
        self.assertEqual(python_comments(text), {1, 3})

    def test_comments_accepts_a_bom(self):
        self.assertEqual(python_comments('\ufeff# first\nvalue = 1\n'), {1})

    def test_comments_returns_none_for_unparsable_text(self):
        self.assertIsNone(python_comments("def broken(:\n"))


class CommentRuleTests(unittest.TestCase):
    def findings(self, after):
        scrubbed = ("GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE", "GIT_OBJECT_DIRECTORY", "GIT_COMMON_DIR")
        saved = {name: os.environ.pop(name) for name in scrubbed if name in os.environ}
        self.addCleanup(os.environ.update, saved)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            hooks = root / "hooks"
            hooks.mkdir()

            def git(*args):
                return subprocess.run(["git", "-c", f"safe.directory={root}", "-c", "user.name=Conventions Test",
                                       "-c", "user.email=test@example.com", "-c", "commit.gpgsign=false",
                                       "-c", f"core.hooksPath={hooks.as_posix()}", *args],
                                      cwd=root, capture_output=True, check=True, encoding="utf-8").stdout

            source = root / SOURCE
            source.parent.mkdir(parents=True)
            source.write_text("int existing = 1;\n", encoding="utf-8")
            git("init", "-q")
            git("add", "-f", "--", SOURCE)
            git("commit", "-qm", "test: add fixture")
            source.write_text("int existing = 1;\n" + after, encoding="utf-8")
            git("commit", "-qam", "test: add a comment")
            original = Path.cwd()
            try:
                os.chdir(root)
                check = Check("HEAD~1", "HEAD")
                check.code()
            finally:
                os.chdir(original)
            return check.findings

    def test_only_a_real_comment_is_reported(self):
        self.assertEqual(self.findings('const char* url = "http://host";\n// note\n'),
                         [("comment", SOURCE, 3, "")])

    def test_comment_markers_in_strings_and_char_literals_are_accepted(self):
        self.assertEqual(self.findings('const char* a = "//";\nchar q = \'"\';\n'), [])

    def test_an_allowed_comment_is_accepted(self):
        self.assertEqual(self.findings("#endif // EXAMPLE_H\n"), [])


if __name__ == "__main__":
    unittest.main()
