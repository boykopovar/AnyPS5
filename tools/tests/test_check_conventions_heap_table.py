import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from check_conventions import Check, short_heap_tables

SOURCE = "core/libs/prx/libSceExample/tests/Example.cpp"

SHORT = ("void RegisterHeap() {\n"
         "    std::array<void*, 7> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release)};\n"
         "    ApplicationHeapRegister_nid_no_patch(api.data());\n"
         "}\n")


def registered(declaration, call="ApplicationHeapRegister_nid_no_patch(api);"):
    return f"void RegisterHeap() {{\n    {declaration}\n    {call}\n}}\n"


class ShortHeapTableTests(unittest.TestCase):
    def test_tables_shorter_than_the_allocator_api(self):
        for declaration, table in (
            ("std::array<void*, 7> api{};", "std::array<void*, 7> api"),
            ("const std::array< void * , 9 > api{};", "std::array< void * , 9 > api"),
            ("void* api[7] = {};", "void* api[7]"),
            ("void *api [ 3 ]{};", "void *api [ 3 ]"),
            ("void* const api[7] {};", "void* const api[7]"),
            ("void* api[010]{};", "void* api[010]"),
            ("void* api[0x9u]{};", "void* api[0x9u]"),
        ):
            with self.subTest(declaration=declaration):
                self.assertEqual(short_heap_tables(registered(declaration)), [(2, 2, table)])

    def test_tables_that_are_long_enough(self):
        for declaration in ("std::array<void*, 10> api{};", "void* api[10] = {};", "void* const api[10]{};", "void* api[0xA]{};",
                            "void* api[1'0]{};", "std::array<const void*, 7> api{};"):
            with self.subTest(declaration=declaration):
                self.assertEqual(short_heap_tables(registered(declaration)), [])

    def test_a_table_split_over_lines(self):
        self.assertEqual(short_heap_tables(registered("std::array<void*,\n        7> api{};", "ApplicationHeapRegister_nid_no_patch(api.data());")),
                         [(2, 3, "std::array<void*, 7> api")])

    def test_a_short_table_nobody_registers(self):
        self.assertEqual(short_heap_tables(registered("std::array<void*, 7> api{};", "Use(api.data());")), [])

    def test_a_same_name_in_another_function(self):
        text = ("void Pages() {\n    void* api[3]{};\n    Use(api);\n}\n" + registered("void* api[10]{};"))
        self.assertEqual(short_heap_tables(text), [])

    def test_the_innermost_declaration_is_registered(self):
        text = "void* api[10]{};\n" + registered("void* api[7]{};")
        self.assertEqual(short_heap_tables(text), [(3, 3, "void* api[7]")])
        text = "void* api[7]{};\n" + registered("void* api[10]{};")
        self.assertEqual(short_heap_tables(text), [])

    def test_a_registration_in_a_nested_block_or_lambda(self):
        self.assertEqual(short_heap_tables(registered("std::array<void*, 7> api{};",
                                                      "for (auto f : q) {\n        ApplicationHeapRegister_nid_no_patch(api.data());\n    }")),
                         [(2, 2, "std::array<void*, 7> api")])
        self.assertEqual(short_heap_tables(registered("void* api[7]{};", "auto f = [&] { ApplicationHeapRegister_nid_no_patch(api); };")),
                         [(2, 2, "void* api[7]")])

    def test_a_class_member_declared_before_or_after_its_use(self):
        use = "    void R() { ApplicationHeapRegister_nid_no_patch(api); }\n"
        self.assertEqual(short_heap_tables("struct H {\n    void* api[7];\n" + use + "};\n"), [(2, 2, "void* api[7]")])
        self.assertEqual(short_heap_tables("struct H {\n" + use + "    void* api[7];\n};\n"), [(3, 3, "void* api[7]")])
        self.assertEqual(short_heap_tables("void* api[7]{};\nstruct H {\n" + use + "    void* api[10];\n};\n"), [])
        self.assertEqual(short_heap_tables("void* api[10]{};\nvoid R() {\n    ApplicationHeapRegister_nid_no_patch(api);\n    void* api[3]{};\n}\n"),
                         [])

    def test_an_array_parameter_is_a_pointer(self):
        self.assertEqual(short_heap_tables("void R(void* api[7]) {\n    ApplicationHeapRegister_nid_no_patch(api);\n}\n"), [])
        self.assertEqual(short_heap_tables("void R(void* api[7]);\nvoid* api[3]{};\nvoid S() {\n    ApplicationHeapRegister_nid_no_patch(api);\n}\n"),
                         [(2, 2, "void* api[3]")])
        self.assertEqual(short_heap_tables(registered("void* api[7]{};", "Run([&] { void* api[3]{}; ApplicationHeapRegister_nid_no_patch(api); });")),
                         [(3, 3, "void* api[3]")])

    def test_a_table_in_a_for_initialiser(self):
        self.assertEqual(short_heap_tables("void R() {\n    for (void* api[7] = {}; ; ) {\n        ApplicationHeapRegister_nid_no_patch(api);\n"
                                           "        break;\n    }\n}\n"), [(2, 2, "void* api[7]")])

    def test_a_std_array_parameter_keeps_its_size(self):
        self.assertEqual(short_heap_tables("void R(std::array<void*, 7> api) {\n    ApplicationHeapRegister_nid_no_patch(api.data());\n}\n"),
                         [(1, 1, "std::array<void*, 7> api")])

    def test_an_array_parameter_shadows_a_global(self):
        self.assertEqual(short_heap_tables("void* api[3]{};\nvoid R(void* api[10]) {\n    ApplicationHeapRegister_nid_no_patch(api);\n}\n"), [])
        self.assertEqual(short_heap_tables("void* api[3]{};\nvoid R(void* api[7]) {\n    ApplicationHeapRegister_nid_no_patch(api);\n}\n"), [])
        self.assertEqual(short_heap_tables("void R(void* api[10]) {\n}\nvoid* api[3]{};\nvoid S() {\n    ApplicationHeapRegister_nid_no_patch(api);\n}\n"),
                         [(3, 3, "void* api[3]")])

    def test_other_spellings_of_a_table(self):
        for declaration, table in (
            ("void* api[] = {a, b, c};", "void* api[]"),
            ("void* api[]{f(a, b), c,};", "void* api[]"),
            ("auto api = std::array<void*, 7>{};", "auto api = std::array<void*, 7>"),
            ("std::array<void*, 7> const api{};", "std::array<void*, 7> const api"),
        ):
            with self.subTest(declaration=declaration):
                self.assertEqual(short_heap_tables(registered(declaration)), [(2, 2, table)])
        self.assertEqual(short_heap_tables(registered("void* api[] = {a, b, c, d, e, f, g, h, i, j};")), [])
        self.assertEqual(short_heap_tables("void R(const std::array<void*, 7>& api) {\n    ApplicationHeapRegister_nid_no_patch(api.data());\n}\n"),
                         [(1, 1, "std::array<void*, 7>& api")])

    def test_a_table_in_an_unnamed_namespace(self):
        text = "namespace {\nvoid* api[7]{};\n}\nint main() {\n    ApplicationHeapRegister_nid_no_patch(api);\n}\n"
        self.assertEqual(short_heap_tables(text), [(2, 2, "void* api[7]")])

    def test_a_for_initialiser_ends_with_its_statement(self):
        text = "void* api[10]{};\nvoid R() {\n    for (void* api[7] = {}; ; ) { break; }\n    ApplicationHeapRegister_nid_no_patch(api);\n}\n"
        self.assertEqual(short_heap_tables(text), [])

    def test_an_unbraced_for_initialiser_ends_with_its_statement(self):
        text = "void* api[10]{};\nvoid R() {\n    for (void* api[7] = {}; false; ) (void)0;\n    ApplicationHeapRegister_nid_no_patch(api);\n}\n"
        self.assertEqual(short_heap_tables(text), [])

    def test_an_if_initialiser_reaches_its_else(self):
        text = ("void R() {\n    if (void* api[7] = {}; false) {\n    } else {\n        ApplicationHeapRegister_nid_no_patch(api);\n"
                "    }\n}\n")
        self.assertEqual(short_heap_tables(text), [(2, 2, "void* api[7]")])

    def test_a_do_body_ends_after_its_condition(self):
        text = ("void R() {\n    if (void* api[7] = {}; true)\n"
                "        do {} while ((ApplicationHeapRegister_nid_no_patch(api), false));\n}\n")
        self.assertEqual(short_heap_tables(text), [(2, 2, "void* api[7]")])
        text = ("void* api[10]{};\nvoid R() {\n    for (void* api[7] = {}; false; ) do {} while (false);\n"
                "    ApplicationHeapRegister_nid_no_patch(api);\n}\n")
        self.assertEqual(short_heap_tables(text), [])

    def test_a_labelled_body_ends_with_its_statement(self):
        text = ("void* api[10]{};\nvoid R() {\n    if (void* api[7] = {}; true) done: {}\n"
                "    ApplicationHeapRegister_nid_no_patch(api);\n}\n")
        self.assertEqual(short_heap_tables(text), [])

    def test_an_if_constexpr_initialiser_is_not_a_parameter(self):
        text = ("void R() {\n    if constexpr (void* api[7] = {}; true) {\n"
                "        ApplicationHeapRegister_nid_no_patch(api);\n    }\n}\n")
        self.assertEqual(short_heap_tables(text), [(2, 2, "void* api[7]")])

    def test_an_attributed_body_ends_with_its_statement(self):
        text = ("void* api[10]{};\nvoid R() {\n    if (void* api[7] = {}; true) [[likely]] {}\n"
                "    ApplicationHeapRegister_nid_no_patch(api);\n}\n")
        self.assertEqual(short_heap_tables(text), [])

    def test_a_case_labelled_body_ends_with_its_statement(self):
        for label in ("case 0:", "case Ns::K:", "case k ? 1 : 2:"):
            with self.subTest(label=label):
                text = ("void* api[10]{};\nvoid R() {\n    if (void* api[7] = {}; true)\n        switch (0) " + label
                        + " {}\n    ApplicationHeapRegister_nid_no_patch(api);\n}\n")
                self.assertEqual(short_heap_tables(text), [])

    def test_a_class_after_preprocessor_lines(self):
        text = "#include <array>\nstruct H {\n    void R() { ApplicationHeapRegister_nid_no_patch(api); }\n    void* api[7];\n};\n"
        self.assertEqual(short_heap_tables(text), [(4, 4, "void* api[7]")])

    def test_a_nested_class_after_an_access_label(self):
        use = "        void R() { ApplicationHeapRegister_nid_no_patch(api); }\n"
        text = "struct Outer {\n    void* api[10];\npublic:\n    struct Inner {\n" + use + "        void* api[7];\n    };\n};\n"
        self.assertEqual(short_heap_tables(text), [(6, 6, "void* api[7]")])

    def test_a_table_at_file_scope(self):
        text = "void* api[7]{};\nvoid RegisterHeap() {\n    ApplicationHeapRegister_nid_no_patch(api);\n}\n"
        self.assertEqual(short_heap_tables(text), [(1, 1, "void* api[7]")])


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

    def test_a_split_table_whose_second_line_changes(self):
        before = registered("std::array<void*,\n        10> api{};", "ApplicationHeapRegister_nid_no_patch(api.data());")
        self.assertEqual(self.findings(before, before.replace("10>", "7>")), [("heap-table", SOURCE, 2, "std::array<void*, 7> api")])

    def test_an_unsized_table_whose_entries_change(self):
        entries = "".join("        nullptr,\n" for _ in range(10))
        before = registered("void* api[] = {\n" + entries + "    };")
        after = before.replace(entries, "".join("        nullptr,\n" for _ in range(6)) + "        nullptr\n")
        self.assertEqual(self.findings(before, after), [("heap-table", SOURCE, 2, "void* api[]")])

    def test_a_table_whose_entries_are_only_removed(self):
        entries = "".join("        nullptr,\n" for _ in range(10))
        before = registered("void* api[] = {\n" + entries + "    };")
        after = before.replace(entries, "".join("        nullptr,\n" for _ in range(7)))
        self.assertEqual(self.findings(before, after), [("heap-table", SOURCE, 2, "void* api[]")])

    def test_a_removal_beside_an_unchanged_short_table(self):
        self.assertEqual(self.findings("int Removed();\n" + SHORT + "int Removed();\n", SHORT), [])

    def test_a_table_in_a_comment_is_not_reported(self):
        self.assertEqual(self.findings("int Existing();\n", "int Existing();\n" + SHORT.replace("    std::array", "    // std::array")),
                         [("comment", SOURCE, 3, "")])


if __name__ == "__main__":
    unittest.main()
