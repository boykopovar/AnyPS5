import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from check_conventions import Check, short_heap_table

SOURCE = "core/libs/prx/libSceExample/tests/Example.cpp"

SHORT = ("void RegisterHeap() {\n"
         "    std::array<void*, 7> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release)};\n"
         "    ApplicationHeapRegister_nid_no_patch(api.data());\n"
         "}\n")


class ShortHeapTableTests(unittest.TestCase):
    def test_tables_shorter_than_the_allocator_api(self):
        for line, match in (
            ("std::array<void*, 7> api{};", "std::array<void*, 7> api"),
            ("const std::array< void * , 9 > api{};", "std::array< void * , 9 > api"),
            ("void* api[7] = {};", "void* api[7]"),
            ("void *api [ 3 ]{};", "void *api [ 3 ]"),
            ("void* const api[7] {};", "void* const api[7]"),
        ):
            with self.subTest(line=line):
                self.assertEqual(short_heap_table(line, {"api"}), match)

    def test_tables_that_are_long_enough_or_not_registered(self):
        for line, registered in (
            ("std::array<void*, 10> api{};", {"api"}),
            ("void* api[10] = {};", {"api"}),
            ("void* const heap[10]{};", {"heap"}),
            ("std::array<void*, 4> pages{};", {"api"}),
            ("std::array<void*, 7> api{};", set()),
            ("std::array<const void*, 7> api{};", {"api"}),
        ):
            with self.subTest(line=line):
                self.assertIsNone(short_heap_table(line, registered))


class HeapTableRuleTests(unittest.TestCase):
    def findings(self, before, after):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)

            def git(*args):
                return subprocess.run(["git", "-c", f"safe.directory={root}", "-c", "user.name=Conventions Test",
                                       "-c", "user.email=test@example.com", "-c", "commit.gpgsign=false", *args],
                                      cwd=root, capture_output=True, check=True, encoding="utf-8").stdout

            source = root / SOURCE
            source.parent.mkdir(parents=True)
            source.write_text(before, encoding="utf-8")
            git("init", "-q")
            git("add", ".")
            git("commit", "-qm", "test: add fixture")
            source.write_text(after, encoding="utf-8")
            git("commit", "-qam", "test: change the fixture")
            original = Path.cwd()
            try:
                os.chdir(root)
                check = Check("HEAD~1", "HEAD")
                check.code()
            finally:
                os.chdir(original)
            return check.findings

    def test_an_added_short_table_is_reported(self):
        self.assertEqual(self.findings("int Existing();\n", "int Existing();\n" + SHORT),
                         [("heap-table", SOURCE, 3, "std::array<void*, 7> api")])

    def test_a_table_of_ten_is_not_reported(self):
        self.assertEqual(self.findings("int Existing();\n", "int Existing();\n" + SHORT.replace("7>", "10>")), [])

    def test_an_unchanged_short_table_is_not_reported(self):
        self.assertEqual(self.findings(SHORT, SHORT + "int Added();\n"), [])

    def test_a_table_registered_by_a_line_the_change_keeps(self):
        before = "void RegisterHeap() {\n    ApplicationHeapRegister_nid_no_patch(api);\n}\n"
        after = "void* api[7]{};\n" + before
        self.assertEqual(self.findings(before, after), [("heap-table", SOURCE, 1, "void* api[7]")])

    def test_a_table_in_a_comment_is_not_reported(self):
        self.assertEqual(self.findings("int Existing();\n", "int Existing();\n" + SHORT.replace("    std::array", "    // std::array")),
                         [("comment", SOURCE, 3, "")])


if __name__ == "__main__":
    unittest.main()
