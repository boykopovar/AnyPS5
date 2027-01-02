import contextlib
import errno
import io
import os
import sys
import tempfile
import unittest
from unittest import mock
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import env_reference

BOTH = ("APS5_", "ANYPS5_")

CODE = """static bool a = std::getenv("APS5_PROFILE_DRAW") != nullptr;
static bool b = IsEnvironmentSet("APS5_TRACE_GPU");
static unsigned long c = kibSetting("APS5_HOST_IMPORT_MIB", 6144);
static unsigned long d = MaskFromEnvironment("APS5_WORKER_AFFINITY_MASK");
static const char* e = std::getenv("ANYPS5_GPU");
static const char* f = std::getenv("PATH");
static const char* g = std::getenv("TZ");
static int h = EnvInt("APS5_THREAD_NICE", -10);
static int i = GetEnvironmentVariableA("APS5_CRASH_INDIRECT_MEMORY", nullptr, 0);
static unsigned long j = configured("APS5_PIPELINE_JOURNAL_MAX_MIB", 1024u) << 20u;
static unsigned long k = PipelineSwitch("APS5_PIPELINE_STORE_ENTRIES", 1024u);
static unsigned long l = configured("APS5_PIPELINE_JOURNAL_THREADS", std::max(1u, hardware / 2u));
static std::size_t m = environmentCount("APS5_PM4_RING", 16, MaximumCapacity, "APS5_PM4_RING must be a number");
static int n = GetEnvironmentVariableW(L"ANYPS5_LOADEXEC_ARGV_SKIP", skip, 2);
static const auto* o = addWideString(u"ANYPS5_LOADEXEC_PARENT");
static unsigned long p = reconfigured("APS5_NOT_A_READ", 1);
static bool q = _wgetenv(L"APS5_WIDE_PRESENT") != nullptr;
static int r = _wtoi(_wgetenv(L"APS5_WIDE_INT"));
static const wchar_t* s = _wgetenv(L"ANYPS5_WIDE_CONFIG");
static const char* t = std::getenv("NOT_AN_ENV");
static std::uint64_t u = std::min<std::uint64_t>(EnvironmentNumber("APS5_CRASH_STACK_BYTES"), std::uint64_t{1} << 20);
static std::uint64_t v = MyEnvironmentNumber("APS5_NOT_A_NUMBER_READ");
"""


class ComputedEnvironmentTests(unittest.TestCase):
    def fixture(self, text):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        root = Path(directory.name)
        (root / "core").mkdir()
        (root / "core" / "Sample.cpp").write_text(text, encoding="utf-8")
        return root

    def check(self, found, rows):
        with tempfile.TemporaryDirectory() as directory:
            doc = Path(directory) / "ENVIRONMENT.md"
            doc.write_text("| Name | Kind |\n|------|------|\n"
                           + "".join(f"| `{row}` | string |\n" for row in rows), encoding="utf-8")
            out = io.StringIO()
            code = env_reference.check(found, doc, BOTH, out)
            return code, out.getvalue()

    def test_a_name_built_from_literals_and_to_string_is_read_for_every_slot(self):
        root = self.fixture('for (std::size_t slot = 0; slot < 2; ++slot) {\n'
                            '    const std::string name = "ANYPS5_PAD_PLAYER_" + std::to_string(slot + 1) + "_SERIAL";\n'
                            '    if (const char* value = std::getenv(name.c_str()); value != nullptr) use(value);\n'
                            '}\n')
        found = env_reference.reads([root / "core"], BOTH)
        self.assertEqual(set(found), {"ANYPS5_PAD_PLAYER_1_SERIAL", "ANYPS5_PAD_PLAYER_2_SERIAL"})
        self.assertEqual(found["ANYPS5_PAD_PLAYER_1_SERIAL"][0][1], 3)

    def test_a_name_that_ends_with_to_string_is_read_for_every_slot(self):
        root = self.fixture('for (int slot = 0; slot < 2; ++slot) {\n'
                            '    const std::string name = "ANYPS5_PAD_PLAYER_" + std::to_string(slot + 1);\n'
                            '    if (const char* value = std::getenv(name.c_str()); value != nullptr) use(value);\n'
                            '}\n')
        found = env_reference.reads([root / "core"], BOTH)
        self.assertEqual(set(found), {"ANYPS5_PAD_PLAYER_1", "ANYPS5_PAD_PLAYER_2"})
        self.assertEqual(found["ANYPS5_PAD_PLAYER_1"][0][1], 3)

    def test_a_name_that_ends_with_to_string_without_a_loop_is_an_undetermined_read(self):
        root = self.fixture('const std::string name = "ANYPS5_PAD_PLAYER_" + std::to_string(slot);\n'
                            'if (const char* value = std::getenv(name.c_str()); value != nullptr) use(value);\n')
        self.assertEqual(set(env_reference.reads([root / "core"], BOTH)), {"ANYPS5_PAD_PLAYER_*"})

    def test_a_name_with_a_runtime_part_after_to_string_is_not_a_pattern(self):
        for tail in (" + suffix", ".append(suffix)", " .append(suffix)"):
            with self.subTest(tail=tail):
                root = self.fixture('for (int slot = 0; slot < 2; ++slot) {\n'
                                    f'    const std::string name = "ANYPS5_PAD_PLAYER_" + std::to_string(slot){tail};\n'
                                    '    if (const char* value = std::getenv(name.c_str()); value != nullptr) use(value);\n'
                                    '}\n')
                self.assertEqual(env_reference.reads([root / "core"], BOTH), {})

    def test_a_computed_name_after_its_loop_ends_is_a_pattern(self):
        for loop in ('for (int slot = 0; slot < 2; ++slot) { consume(slot); }\n', 'for (int slot = 0; slot < 2; ++slot) consume(slot);\n'):
            for suffix in ("", ' + "_SERIAL"'):
                with self.subTest(loop=loop, suffix=suffix):
                    root = self.fixture(loop + 'const int slot = current_slot();\n'
                                        f'const std::string name = "ANYPS5_PAD_PLAYER_" + std::to_string(slot){suffix};\n'
                                        'const char* value = std::getenv(name.c_str());\n')
                    self.assertEqual(set(env_reference.reads([root / "core"], BOTH)),
                                     {"ANYPS5_PAD_PLAYER_*" + ("_SERIAL" if suffix else "")})

    def test_a_loop_body_ends_where_its_statement_ends(self):
        declaration = ('const std::string name = "ANYPS5_PAD_PLAYER_" + std::to_string(slot + 1) + "_SERIAL";\n'
                       'std::getenv(name.c_str());\n')
        expanded = {"ANYPS5_PAD_PLAYER_1_SERIAL", "ANYPS5_PAD_PLAYER_2_SERIAL"}
        for body, expected in (
                ('for (int slot = 0; slot < 2; ++slot)\n    if (enabled) {\n        consume(slot);\n' + declaration + '}\n', expanded),
                ('for (int slot = 0; slot < 2; ++slot)\n    if (enabled) consume(slot);\n    else {\n' + declaration + '}\n', expanded),
                ('for (int slot = 0; slot < 2; ++slot)\n    if constexpr (Enabled) consume(slot);\n    else {\n' + declaration + '}\n',
                 expanded),
                ('for (int slot = 0; slot < 2; ++slot) {\n    consume("}", \'}\');\n' + declaration + '}\n', expanded),
                ('for (int slot = 0; slot < 2; ++slot) { consume("{", \'{\'); }\nconst int slot = current_slot();\n' + declaration,
                 {"ANYPS5_PAD_PLAYER_*_SERIAL"})):
            with self.subTest(body=body):
                root = self.fixture(body)
                self.assertEqual(set(env_reference.reads([root / "core"], BOTH)), expected)

    def test_computed_names_use_the_exclusive_loop_bound(self):
        for start, bound, expected in ((2, 4, {"ANYPS5_PAD_PLAYER_3_SERIAL", "ANYPS5_PAD_PLAYER_4_SERIAL"}),
                                       (2, 2, set()), (0, 0, set())):
            with self.subTest(start=start, bound=bound):
                root = self.fixture(f'for (std::size_t slot = {start}; slot < {bound}; ++slot) {{\n'
                                    '    const std::string name = "ANYPS5_PAD_PLAYER_" + std::to_string(slot + 1) + "_SERIAL";\n'
                                    '    if (const char* value = std::getenv(name.c_str()); value != nullptr) use(value);\n'
                                    '}\n')
                self.assertEqual(set(env_reference.reads([root / "core"], BOTH)), expected)

    def test_a_computed_name_no_reader_uses_is_not_a_read(self):
        root = self.fixture('const std::string name = "ANYPS5_PAD_PLAYER_" + std::to_string(slot + 1) + "_SERIAL";\n')
        self.assertEqual(env_reference.reads([root / "core"], BOTH), {})

    def test_a_built_name_without_to_string_is_not_a_pattern(self):
        root = self.fixture('const std::string name = "ANYPS5_PAD_PLAYER_SERIAL" + suffix;\n'
                            'if (const char* value = std::getenv(name.c_str()); value != nullptr) use(value);\n')
        self.assertEqual(env_reference.reads([root / "core"], BOTH), {})

    def test_computed_names_resolve_binary_and_suffixed_integer_literals(self):
        for start, bound, offset, constants in (
            ("0u", "0b10UL", "1u", ""),
            ("0b0", "Count", "0b1", "constexpr std::size_t Count = 0b1'0ULL;\n"),
            ("0ULL", "items.size()", "0x1u",
             "using Items = std::array<int, 0b10U>;\nItems items;\n"),
        ):
            with self.subTest(start=start, bound=bound, offset=offset):
                root = self.fixture(constants + f'for (std::size_t slot = {start}; slot < {bound}; ++slot) {{\n'
                                    f'    const std::string name = "ANYPS5_PAD_PLAYER_" + std::to_string(slot + {offset}) + "_SERIAL";\n'
                                    '    if (const char* value = std::getenv(name.c_str()); value != nullptr) use(value);\n'
                                    '}\n')
                names = env_reference.reads([root / "core"], BOTH)
                self.assertEqual(set(names), {"ANYPS5_PAD_PLAYER_1_SERIAL", "ANYPS5_PAD_PLAYER_2_SERIAL"})

    def test_a_loop_bound_through_a_constant_array_size_resolves_every_slot(self):
        root = self.fixture('inline constexpr std::size_t Slots = 4;\n'
                            'using Serials = std::array<std::string, Slots>;\n'
                            'Serials serials;\n'
                            'for (std::size_t slot = 0; slot < serials.size(); ++slot) {\n'
                            '    const std::string name = "ANYPS5_PAD_PLAYER_" + std::to_string(slot + 1) + "_SERIAL";\n'
                            '    if (const char* value = std::getenv(name.c_str()); value != nullptr) use(value);\n'
                            '}\n')
        found = env_reference.reads([root / "core"], BOTH)
        self.assertEqual(set(found), {"ANYPS5_PAD_PLAYER_1_SERIAL", "ANYPS5_PAD_PLAYER_2_SERIAL",
                                      "ANYPS5_PAD_PLAYER_3_SERIAL", "ANYPS5_PAD_PLAYER_4_SERIAL"})
        self.assertEqual(found["ANYPS5_PAD_PLAYER_4_SERIAL"][0][1], 6)

    def test_computed_names_do_not_treat_bound_expression_prefixes_as_literals(self):
        for expression, bound, declarations in (
            ("2 * 2", "Slots", ""),
            ("1 << 2", "serials.size()", "using Serials = std::array<int, Slots>;\nSerials serials;\n"),
        ):
            with self.subTest(expression=expression, bound=bound):
                root = self.fixture(f'constexpr std::size_t Slots = {expression};\n' + declarations
                                    + f'for (std::size_t slot = 0; slot < {bound}; ++slot) {{\n'
                                    '    const std::string name = "ANYPS5_PAD_PLAYER_" + std::to_string(slot + 1) + "_SERIAL";\n'
                                    '    if (const char* value = std::getenv(name.c_str()); value != nullptr) use(value);\n'
                                    '}\n')
                names = env_reference.reads([root / "core"], BOTH)
                self.assertEqual(set(names), {"ANYPS5_PAD_PLAYER_*_SERIAL"})

    def test_a_computed_name_without_a_loop_is_an_undetermined_read(self):
        root = self.fixture('const std::string name = "ANYPS5_PAD_PLAYER_" + std::to_string(slot + 1) + "_SERIAL";\n'
                            'if (const char* value = std::getenv(name.c_str()); value != nullptr) use(value);\n')
        found = env_reference.reads([root / "core"], BOTH)
        self.assertEqual(set(found), {"ANYPS5_PAD_PLAYER_*_SERIAL"})
        code, text = self.check(found, ["ANYPS5_PAD_PLAYER_1_SERIAL", "ANYPS5_PAD_PLAYER_2_SERIAL",
                                        "ANYPS5_PAD_PLAYER_3_SERIAL", "ANYPS5_PAD_PLAYER_4_SERIAL"])
        self.assertEqual(code, 1)
        self.assertIn("ANYPS5_PAD_PLAYER_*_SERIAL is read at ", text)
        self.assertIn("the names it can take are not known", text)
        self.assertNotIn("has a row in", text)
        self.assertIn("0 name(s) undocumented, 0 stale, 1 undetermined", text)

    def test_a_loop_bound_the_scanner_cannot_read_is_an_undetermined_read(self):
        root = self.fixture('std::size_t Count();\n'
                            'for (std::size_t slot = 0; slot < Count(); ++slot) {\n'
                            '    const std::string name = "ANYPS5_PAD_PLAYER_" + std::to_string(slot + 1) + "_SERIAL";\n'
                            '    if (const char* value = std::getenv(name.c_str()); value != nullptr) use(value);\n'
                            '}\n')
        found = env_reference.reads([root / "core"], BOTH)
        self.assertEqual(set(found), {"ANYPS5_PAD_PLAYER_*_SERIAL"})

    def test_a_loop_text_inside_a_string_literal_does_not_expand_a_computed_name(self):
        root = self.fixture('template <class F> void Log(const char*, F);\n'
                            'void Sample(int slot) {\n'
                            '    Log("for (int slot = 0; slot < 9; ++slot)", [&] {\n'
                            '        const std::string name = "ANYPS5_PAD_PLAYER_" + std::to_string(slot);\n'
                            '        std::getenv(name.c_str());\n'
                            '    });\n'
                            '}\n')
        self.assertEqual(set(env_reference.reads([root / "core"], BOTH)), {"ANYPS5_PAD_PLAYER_*"})

    def test_computed_reads_ignores_comments_and_raw_strings(self):
        source = ('/*\n'
                  'for (int slot = 0; slot < 2; ++slot) {\n'
                  '    const std::string a = "APS5_COMMENT_" + std::to_string(slot);\n'
                  '    std::getenv(a.c_str());\n'
                  '}\n'
                  '*/\n'
                  'const char* doc = R"(\n'
                  'for (int slot = 0; slot < 2; ++slot) {\n'
                  '    const std::string b = "APS5_RAW_" + std::to_string(slot);\n'
                  '    std::getenv(b.c_str());\n'
                  '}\n'
                  ')";\n')
        self.assertEqual(env_reference.computed_reads(source, BOTH), [])

    def test_literal_bearing_loop_bounds_are_not_resolved_as_bare_identifiers(self):
        for bound in ('"abc"_count', 'R"(abc)"_count', "'a'_count"):
            with self.subTest(bound=bound):
                root = self.fixture('constexpr int _count = 2;\n'
                                    f'for (int slot = 0; slot < {bound}; ++slot) {{\n'
                                    '    const std::string name = "ANYPS5_PAD_PLAYER_" + std::to_string(slot);\n'
                                    '    std::getenv(name.c_str());\n'
                                    '}\n')
                self.assertEqual(set(env_reference.reads([root / "core"], BOTH)), {"ANYPS5_PAD_PLAYER_*"})

    def test_commented_identifier_and_numeric_loop_bounds_still_resolve(self):
        for header, bound in (('constexpr int kCount = 2;\n', '/* max */ kCount /* slots */'), ('', '/* max */ 2')):
            with self.subTest(bound=bound):
                root = self.fixture(header + f'for (int slot = 0; slot < {bound}; ++slot) {{\n'
                                    '    const std::string name = "ANYPS5_PAD_PLAYER_" + std::to_string(slot);\n'
                                    '    std::getenv(name.c_str());\n'
                                    '}\n')
                self.assertEqual(set(env_reference.reads([root / "core"], BOTH)),
                                 {"ANYPS5_PAD_PLAYER_0", "ANYPS5_PAD_PLAYER_1"})

    def test_check_accepts_documented_rows_for_every_expanded_name(self):
        found = {name: [("core/Sample.cpp", 3, "string", "")]
                 for name in ("ANYPS5_PAD_PLAYER_1_SERIAL", "ANYPS5_PAD_PLAYER_2_SERIAL")}
        code, text = self.check(found, ["ANYPS5_PAD_PLAYER_1_SERIAL", "ANYPS5_PAD_PLAYER_2_SERIAL"])
        self.assertEqual((code, text), (0, "2 name(s), all documented\n"))

    def test_check_reports_expanded_names_without_rows(self):
        found = {name: [("core/Sample.cpp", 3, "string", "")]
                 for name in ("ANYPS5_PAD_PLAYER_1_SERIAL", "ANYPS5_PAD_PLAYER_2_SERIAL")}
        code, text = self.check(found, ["ANYPS5_OTHER_SERIAL"])
        self.assertEqual(code, 1)
        self.assertIn("ANYPS5_PAD_PLAYER_1_SERIAL is read at core/Sample.cpp:3 but has no row", text)
        self.assertIn("ANYPS5_PAD_PLAYER_2_SERIAL is read at core/Sample.cpp:3 but has no row", text)
        self.assertIn("ANYPS5_OTHER_SERIAL has a row", text)
        self.assertIn("2 name(s) undocumented, 1 stale", text)

    def test_check_reports_names_of_a_pattern_whose_documentation_is_partial(self):
        found = {name: [("core/Sample.cpp", 3, "string", "")]
                 for name in ("ANYPS5_PAD_PLAYER_1_SERIAL", "ANYPS5_PAD_PLAYER_2_SERIAL",
                              "ANYPS5_PAD_PLAYER_3_SERIAL", "ANYPS5_PAD_PLAYER_4_SERIAL")}
        code, text = self.check(found, ["ANYPS5_PAD_PLAYER_1_SERIAL"])
        self.assertEqual(code, 1)
        self.assertIn("ANYPS5_PAD_PLAYER_2_SERIAL is read at core/Sample.cpp:3 but has no row", text)
        self.assertIn("ANYPS5_PAD_PLAYER_3_SERIAL is read at core/Sample.cpp:3 but has no row", text)
        self.assertIn("ANYPS5_PAD_PLAYER_4_SERIAL is read at core/Sample.cpp:3 but has no row", text)
        self.assertNotIn("ANYPS5_PAD_PLAYER_1_SERIAL has a row", text)
        self.assertIn("3 name(s) undocumented, 0 stale", text)


class EnvReferenceTests(unittest.TestCase):
    def test_adjacent_narrow_literals_form_a_direct_getenv_name(self):
        root = self.fixture()
        source = root / "core" / "Sample.cpp"
        source.write_text('auto first = std::getenv("APS5_" "X");\n'
                          'auto second = std::getenv("APS5_" /* joined */\n'
                          '    "Y");\n'
                          'auto dynamic = std::getenv("APS5_" ENV_SUFFIX);\n'
                          '// auto ignored = std::getenv("APS5_COMMENT");\n', encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertEqual(set(found), {"APS5_X", "APS5_Y"})
        self.assertEqual(found["APS5_X"][0][1], 1)
        self.assertEqual(found["APS5_Y"][0][1], 2)

    def test_python_comments_do_not_create_reads(self):
        root = self.fixture()
        (root / "core" / "Sample.cpp").unlink()
        source = root / "core" / "settings.py"
        source.write_text('import os\n'
                          'message = "hash # is part of a string\u2028also here"\n'
                          '# getenv("APS5_COMMENT")\n'
                          'value = os.getenv("APS5_REAL")  # getenv("APS5_INLINE")\n'
                          'generated = \'\'\'\nstd::getenv("APS5_GENERATED");\n\'\'\'\n', encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertEqual(set(found), {"APS5_REAL", "APS5_GENERATED"})
        self.assertEqual(found["APS5_REAL"][0][1], 4)
        self.assertEqual(found["APS5_GENERATED"][0][1], 6)

    def test_invalid_python_tokens_report_the_source(self):
        root = self.fixture()
        source = root / "core" / "broken.py"
        source.write_text('value = getenv("APS5_REAL"\n', encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "cannot tokenize .*broken.py"):
            env_reference.reads([root / "core"])

    def test_reader_identifiers_require_a_token_boundary(self):
        root = self.fixture()
        source = root / "core" / "Sample.cpp"
        source.write_text('auto a = custom_getenv("APS5_FAKE");\n'
                          'auto b = reEnvInt("APS5_FAKE2", 1);\n'
                          'auto c = std::getenv("APS5_REAL");\n'
                          'auto d = os.getenv("APS5_PYTHON");\n', encoding="utf-8")
        self.assertEqual(set(env_reference.reads([root / "core"])), {"APS5_REAL", "APS5_PYTHON"})

    def test_tool_scripts_are_read_through_environ_get(self):
        root = self.fixture()
        (root / "tools").mkdir()
        source = root / "tools" / "nid_names.py"
        source.write_text('parser.add_argument("--db", default=os.environ.get("ANYPS5_NID_DB"))\n'
                          'other = os.environ.get(NAME)\n', encoding="utf-8")
        found = env_reference.reads([root / "tools"])
        self.assertEqual(found, {"ANYPS5_NID_DB": [(source.as_posix(), 1, "string", "")]})

    def test_environ_get_accepts_single_quotes(self):
        root = self.fixture()
        (root / "tools").mkdir()
        source = root / "tools" / "single.py"
        source.write_text("value = os.environ.get('ANYPS5_SINGLE', '1')\n", encoding="utf-8")
        found = env_reference.reads([root / "tools"])
        self.assertEqual({name: [site[:3] for site in sites] for name, sites in found.items()},
                         {"ANYPS5_SINGLE": [(source.as_posix(), 1, "string")]})

    def test_python_environ_subscripts_count_reads_but_not_writes_or_deletes(self):
        root = self.fixture()
        (root / "tools").mkdir()
        source = root / "tools" / "indexed.py"
        source.write_text('value = os.environ["APS5_IN"]\n'
                          'os.environ["ANYPS5_OUT"] = "value"\n'
                          'del os.environ["APS5_OLD"]\n'
                          'other = os.environ[name]\n'
                          'mapping = {"APS5_DICTIONARY_KEY": "value"}\n', encoding="utf-8")
        found = env_reference.reads([root / "tools"])
        self.assertEqual(found, {"APS5_IN": [(source.as_posix(), 1, "string", "")]})

    def test_python_environ_subscripts_accept_both_quote_styles(self):
        root = self.fixture()
        (root / "tools").mkdir()
        source = root / "tools" / "quotes.py"
        source.write_text("single = os.environ [ 'ANYPS5_SINGLE' ]\n"
                          'double = os.environ["APS5_DOUBLE"]\n', encoding="utf-8")
        found = env_reference.reads([root / "tools"])
        self.assertEqual(found, {"ANYPS5_SINGLE": [(source.as_posix(), 1, "string", "")],
                                 "APS5_DOUBLE": [(source.as_posix(), 2, "string", "")]})

    def test_tool_fixtures_are_skipped_for_relative_and_absolute_roots(self):
        root = self.fixture()
        (root / "tools" / "tests").mkdir(parents=True)
        (root / "tools" / "real.py").write_text('os.environ.get("ANYPS5_REAL")\n', encoding="utf-8")
        (root / "tools" / "tests" / "test_real.py").write_text('os.environ.get("ANYPS5_FIXTURE")\n', encoding="utf-8")
        previous = os.getcwd()
        os.chdir(root)
        try:
            for scan_root in ("tools", "./tools", ".", root / "tools", root):
                with self.subTest(root=str(scan_root)):
                    names = set(env_reference.reads([scan_root]))
                    self.assertIn("ANYPS5_REAL", names)
                    self.assertNotIn("ANYPS5_FIXTURE", names)
        finally:
            os.chdir(previous)

    def test_switch_on_reads_a_constant_and_a_literal_name(self):
        root = self.fixture()
        (root / "core" / "Switch.hpp").write_text(
            'inline constexpr const char* FieldsSwitch = "APS5_SWITCH_CONSTANT";\n', encoding="utf-8")
        source = root / "core" / "Switch.cpp"
        source.write_text(
            '#include "Switch.hpp"\n'
            "auto fields = SwitchOn(FieldsSwitch);\n"
            'auto literal = SwitchOn\n    ("APS5_SWITCH_LITERAL");\n'
            'auto other = MySwitchOn("APS5_SWITCH_OTHER");\n'
            'auto expression = SwitchOn("APS5_SWITCH_EXPRESSION" + offset);\n', encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertEqual({name: locations for name, locations in found.items() if name.startswith("APS5_SWITCH_")}, {
            "APS5_SWITCH_CONSTANT": [(source.as_posix(), 2, "string", "")],
            "APS5_SWITCH_LITERAL": [(source.as_posix(), 3, "string", "")],
        })

    def fixture(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        root = Path(directory.name)
        (root / "core").mkdir()
        (root / "core" / "Sample.cpp").write_text(CODE, encoding="utf-8")
        return root

    def test_reads_find_every_reader_form_and_ignore_other_names(self):
        root = self.fixture()
        found = env_reference.reads([root / "core"], BOTH)
        self.assertEqual(
            set(found),
            {"APS5_PROFILE_DRAW", "APS5_TRACE_GPU", "APS5_HOST_IMPORT_MIB",
             "APS5_WORKER_AFFINITY_MASK", "ANYPS5_GPU", "APS5_THREAD_NICE",
             "APS5_CRASH_INDIRECT_MEMORY", "APS5_PIPELINE_JOURNAL_MAX_MIB",
             "APS5_PIPELINE_STORE_ENTRIES", "APS5_PIPELINE_JOURNAL_THREADS", "APS5_PM4_RING",
             "ANYPS5_LOADEXEC_ARGV_SKIP", "ANYPS5_LOADEXEC_PARENT",
             "ANYPS5_WIDE_CONFIG", "APS5_WIDE_PRESENT", "APS5_WIDE_INT",
             "APS5_CRASH_STACK_BYTES"})
        self.assertEqual(found["APS5_PROFILE_DRAW"][0][1], 1)
        self.assertEqual(found["APS5_THREAD_NICE"][0][2:], ("integer", "-10"))
        self.assertEqual(found["APS5_HOST_IMPORT_MIB"][0][2:], ("integer", "6144"))
        self.assertEqual(found["APS5_PIPELINE_JOURNAL_MAX_MIB"][0][2:], ("integer", "1024"))
        self.assertEqual(found["APS5_PIPELINE_STORE_ENTRIES"][0][2:], ("integer", "1024"))
        self.assertEqual(found["APS5_PIPELINE_JOURNAL_THREADS"][0][2:], ("integer", ""))
        self.assertEqual(found["APS5_PM4_RING"][0][2:], ("integer", "16"))
        self.assertEqual(found["ANYPS5_LOADEXEC_ARGV_SKIP"][0][2:], ("string", ""))
        self.assertEqual(found["ANYPS5_LOADEXEC_PARENT"][0][2:], ("string", ""))
        self.assertEqual(found["ANYPS5_WIDE_CONFIG"][0][2:], ("string", ""))
        self.assertEqual(found["APS5_WIDE_PRESENT"][0][2:], ("presence", ""))
        self.assertEqual(found["APS5_WIDE_INT"][0][2:], ("integer", ""))
        self.assertEqual(found["APS5_CRASH_STACK_BYTES"][0][2:], ("integer", ""))

    def test_reads_environmental_variable_with_multiline_getenv(self):
        root = self.fixture()
        source = root / "core" / "Sample.cpp"
        source.write_text(
            'static const char* value = std::getenv(\n'
            '    "APS5_MULTILINE");\n',
            encoding="utf-8"
        )

        found = env_reference.reads([root / "core"])
        self.assertIn("APS5_MULTILINE", found)

    def test_mebibyte_reads_are_integers_with_their_default(self):
        root = self.fixture()
        source = root / "core" / "Sample.cpp"
        source.write_text('static const std::uint64_t a = MebibytesFromEnvironment("APS5_POOL_MIB", 64);\n'
                          'static const std::uint64_t b = MebibytesFromEnvironment \t( "APS5_POOL_TOTAL_MIB" , 256);\n'
                          'static constexpr const char* POOL_ENV = "APS5_POOL_CONSTANT_MIB";\n'
                          'static const std::uint64_t c = MebibytesFromEnvironment(POOL_ENV, 8);\n'
                          'static const std::uint64_t d = MyMebibytesFromEnvironment("APS5_NOT_A_MEBIBYTE_READ", 1);\n',
                          encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertEqual(found["APS5_POOL_MIB"], [(source.as_posix(), 1, "integer", "64")])
        self.assertEqual(found["APS5_POOL_TOTAL_MIB"], [(source.as_posix(), 2, "integer", "256")])
        self.assertEqual(found["APS5_POOL_CONSTANT_MIB"], [(source.as_posix(), 4, "integer", "")])
        self.assertNotIn("APS5_NOT_A_MEBIBYTE_READ", found)

    def test_captured_environment_key_comparison_is_a_read(self):
        root = self.fixture()
        source = root / "core" / "Sample.cpp"
        source.write_text(
            'const bool allPhases = std::any_of(summary.environment.begin(), summary.environment.end(),'
            ' [](const auto& entry) { return entry.first == "APS5_TRACE_ALL_PHASES" && entry.second == "1"; });\n'
            'auto key = summary.environment[index].first == "ANYPS5_CAPTURED_KEY";\n'
            'auto other = pair.first == "NOT_AN_ENV";\n',
            encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertEqual(found["APS5_TRACE_ALL_PHASES"], [(source.as_posix(), 1, "string", "")])
        self.assertEqual(found["ANYPS5_CAPTURED_KEY"], [(source.as_posix(), 2, "string", "")])
        self.assertNotIn("NOT_AN_ENV", found)

    def test_environment_path_reads_use_the_wide_literal_name(self):
        root = self.fixture()
        source = root / "core" / "Sample.cpp"
        source.write_text('static const auto path = EnvironmentPath(L"APS5_PAD_REPLAY", "APS5_PAD_REPLAY");\n'
                          'static const auto other = EnvironmentPath(L"APS5_PAD_RECORD", "APS5_OTHER_NAME");\n',
                          encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertEqual(found["APS5_PAD_REPLAY"], [(source.as_posix(), 1, "string", "")])
        self.assertNotIn("APS5_PAD_RECORD", found)

    def test_hexadecimal_and_digit_separated_defaults_are_read_whole(self):
        root = self.fixture()
        source = root / "core" / "Sample.cpp"
        lines = (('kibSetting("ANYPS5_A_KIB", 0x400)', "integer", "0x400"),
                 ('EnvInt("ANYPS5_B", 1\'000)', "integer", "1'000"),
                 ('kibSetting("ANYPS5_C_KIB", 0X20)', "integer", "0X20"),
                 ('kibSetting("ANYPS5_D_KIB", 1024)', "integer", "1024"),
                 ('EnvInt("ANYPS5_E", -0x10)', "integer", "-0x10"),
                 ('configured("ANYPS5_F", 0xFF\'FFu)', "integer", "0xFF'FF"),
                 ('environmentCount("ANYPS5_G", 0x10, Maximum, "message")', "integer", "0x10"),
                 ('MebibytesFromEnvironment("ANYPS5_H_MIB", 1\'024)', "integer", "1'024"),
                 ('std::getenv("ANYPS5_I") ? 1 : 0x2A', "string", "0x2A"),
                 ('std::getenv("ANYPS5_J") ? 1 : 4\'096', "string", "4'096"),
                 ('std::getenv("ANYPS5_K") ? 1 : -1L', "string", "-1"),
                 ('std::getenv("ANYPS5_L") ? 1 : - 0x20', "string", "-0x20"),
                 ('std::getenv("ANYPS5_M") ? 1 : +64', "string", "+64"))
        source.write_text("".join(f"static auto value{index} = {line[0]};\n" for index, line in enumerate(lines)), encoding="utf-8")
        found = env_reference.reads([root / "core"])
        for index, (line, kind, default) in enumerate(lines):
            with self.subTest(line=line):
                name = line[line.index('"') + 1:line.index('"', line.index('"') + 1)]
                self.assertEqual(found[name], [(source.as_posix(), index + 1, kind, default)])

    def test_named_and_expression_defaults_are_read_without_a_default(self):
        root = self.fixture()
        source = root / "core" / "Sample.cpp"
        lines = (('environmentCount("ANYPS5_G", Maximum, Maximum, "m")', "integer", ""),
                 ('kibSetting("ANYPS5_A_KIB", 64 * 1024)', "integer", ""),
                 ('EnvInt("ANYPS5_B", INT_MIN)', "integer", ""),
                 ('EnvInt("ANYPS5_C", +3)', "integer", "+3"),
                 ('MebibytesFromEnvironment("ANYPS5_H_MIB", Default)', "integer", ""),
                 ('EnvInt("ANYPS5_CONDITIONAL", enabled ? 1 : 2)', "integer", ""),
                 ('kibSetting("ANYPS5_I_KIB", enabled ? 1 : 2)', "integer", ""),
                 ('environmentCount("ANYPS5_J", enabled ? 1 : 2, Maximum, "m")', "integer", ""),
                 ('MebibytesFromEnvironment("ANYPS5_K_MIB", enabled ? 1 : 2)', "integer", ""),
                 ('configured("ANYPS5_L", enabled ? 1 : 2)', "integer", "2"),
                 ('PipelineSwitch("ANYPS5_M", enabled ? 1 : 2)', "integer", "2"))
        source.write_text("".join(f"static auto value{index} = {line[0]};\n" for index, line in enumerate(lines)), encoding="utf-8")
        found = env_reference.reads([root / "core"])
        for index, (line, kind, default) in enumerate(lines):
            with self.subTest(line=line):
                name = line[line.index('"') + 1:line.index('"', line.index('"') + 1)]
                self.assertEqual(found.get(name), [(source.as_posix(), index + 1, kind, default)])

    def test_number_readers_with_a_fallback_argument_are_reads(self):
        root = self.fixture()
        source = root / "core" / "Sample.cpp"
        lines = (('EnvironmentNumber("ANYPS5_A", options.chunk)', "integer", ""),
                 ('std::max<std::uint64_t>(1u, EnvironmentNumber("ANYPS5_B", 64u))', "integer", "64"),
                 ('environmentCount("ANYPS5_C", DefaultWords, Maximum, "message")', "integer", ""),
                 ('environmentCount("ANYPS5_D", 16u, Maximum, "message")', "integer", "16"),
                 ('EnvironmentNumber("ANYPS5_G", 1u << 20u)', "integer", ""),
                 ('EnvironmentNumber("ANYPS5_H", 64 * DefaultPageCount)', "integer", ""),
                 ('EnvironmentNumber("ANYPS5_I", 0x40 )', "integer", "0x40"),
                 ('environmentCount("ANYPS5_J", 8u * Kib, Maximum, "message")', "integer", ""),
                 ('environmentCount("ANYPS5_K", 4 - 1, Maximum, "message")', "integer", ""),
                 ('MyEnvironmentNumber("ANYPS5_E", 1)', None, None),
                 ('EnvironmentNumberOf("ANYPS5_F", 1)', None, None))
        source.write_text("".join(f"static auto value{index} = {line[0]};\n" for index, line in enumerate(lines)), encoding="utf-8")
        found = env_reference.reads([root / "core"])
        for index, (line, kind, default) in enumerate(lines):
            with self.subTest(line=line):
                name = line[line.index('"') + 1:line.index('"', line.index('"') + 1)]
                expected = [(source.as_posix(), index + 1, kind, default)] if kind is not None else None
                self.assertEqual(found.get(name), expected)

    def test_a_generated_header_must_list_exactly_the_names_read(self):
        found = {"APS5_A": [("core/A.cpp", 1, "string", "")], "ANYPS5_B": [("core/B.cpp", 2, "string", "")]}
        with tempfile.TemporaryDirectory() as directory:
            header = Path(directory) / "Names.hpp"
            for rows, code, text in (
                    (['    {"ANYPS5_B", "string"},', '\t{"APS5_A", "presence"},', '    "APS5_BARE",'], 0, "2 name(s), all listed\n"),
                    (['    {"APS5_A", "string"},'], 1, f"error: ANYPS5_B is read at core/B.cpp:2 but is not listed in {header}\n"
                                         "1 name(s) unlisted, 0 listed but not read\n"),
                    (['    {"APS5_A", "string"},', '    {"ANYPS5_B", "integer"},', '    {"APS5_GONE", "path"},'], 1,
                     f"error: APS5_GONE is listed in {header} but the code does not read it\n"
                     "0 name(s) unlisted, 1 listed but not read\n")):
                with self.subTest(rows=rows):
                    header.write_text("inline constexpr BootFeatureSwitch Names[] = {\n" + "\n".join(rows) + "\n};\n", encoding="utf-8")
                    out = io.StringIO()
                    self.assertEqual((env_reference.check_header(found, header, BOTH, out), out.getvalue()), (code, text))
            out = io.StringIO()
            self.assertEqual(env_reference.check_header(found, Path(directory) / "missing.hpp", BOTH, out), 1)

    def test_long_multiline_reads_are_checked_and_keep_their_locations(self):
        root = self.fixture()
        source = root / "core" / "Sample.cpp"
        source.write_text('auto a = std::getenv(\n\n\n\n"APS5_DEEP_STRING");\n'
                          'auto b = EnvInt(\n\n\n\n"APS5_DEEP_COUNT", 17);\n', encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertEqual(found["APS5_DEEP_STRING"], [(source.as_posix(), 1, "string", "")])
        self.assertEqual(found["APS5_DEEP_COUNT"], [(source.as_posix(), 6, "integer", "17")])
        doc = root / "ENVIRONMENT.md"
        doc.write_text("", encoding="utf-8")
        out = io.StringIO()
        self.assertEqual(env_reference.check(found, doc, BOTH, out), 1)
        self.assertIn("APS5_DEEP_STRING", out.getvalue())
        self.assertIn("APS5_DEEP_COUNT", out.getvalue())

    def test_long_multiline_reads_keep_surrounding_expression_context(self):
        root = self.fixture()
        source = root / "core" / "Sample.cpp"
        source.write_text('auto a = std::getenv(\n\n\n\n"APS5_DEEP_PRESENT") != nullptr;\n'
                          'auto b = atoi(\n\n\n\nstd::getenv(\n\n\n\n"APS5_DEEP_INTEGER"));\n'
                          'auto c = std::getenv(\n\n\n\n"APS5_DEEP_DEFAULT") ? 0 : 99;\n',
                          encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertEqual(found["APS5_DEEP_PRESENT"], [(source.as_posix(), 1, "presence", "")])
        self.assertEqual(found["APS5_DEEP_INTEGER"], [(source.as_posix(), 10, "integer", "")])
        self.assertEqual(found["APS5_DEEP_DEFAULT"], [(source.as_posix(), 15, "string", "99")])

    def test_short_reads_in_long_expressions_keep_their_kind_and_default(self):
        root = self.fixture()
        source = root / "core" / "Sample.cpp"
        source.write_text('auto integer = atoi(\n\n\n\nstd::getenv("APS5_SHORT_INTEGER"));\n'
                          'auto present = std::getenv("APS5_SHORT_PRESENT")\n\n\n\n!= nullptr;\n'
                          'auto text = std::getenv("APS5_STILL_STRING");\n'
                          'if (text != nullptr) text = nullptr;\n'
                          'auto fallback = std::getenv("APS5_SHORT_DEFAULT")\n\n\n\n? 1 : 42;\n',
                          encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertEqual(found["APS5_SHORT_INTEGER"], [(source.as_posix(), 5, "integer", "")])
        self.assertEqual(found["APS5_SHORT_PRESENT"], [(source.as_posix(), 6, "presence", "")])
        self.assertEqual(found["APS5_STILL_STRING"], [(source.as_posix(), 11, "string", "")])
        self.assertEqual(found["APS5_SHORT_DEFAULT"], [(source.as_posix(), 13, "string", "42")])

    def test_statement_boundaries_ignore_comments_and_literals(self):
        cases = (
            ('auto value = atoi(/* ;{} */ std::getenv("APS5_VALUE"));', "integer", ""),
            ('auto value = std::getenv("APS5_VALUE") /* ;{} */ != nullptr;', "presence", ""),
            ("auto value = std::getenv(\"APS5_VALUE\") ? ';' : 99;", "string", "99"),
            ('auto value = std::atoi((std::puts(R"tag(;{})tag"), std::getenv("APS5_VALUE")));', "integer", ""),
            ('auto value = std::atoi((std::puts(";{}"), std::getenv("APS5_VALUE")));', "integer", ""),
        )
        root = self.fixture()
        source = root / "core" / "Sample.cpp"
        for text, kind, default in cases:
            with self.subTest(source=text):
                source.write_text(text + "\n", encoding="utf-8")
                found = env_reference.reads([root / "core"])
                self.assertEqual(found["APS5_VALUE"], [(source.as_posix(), 1, kind, default)])

    def test_multiple_reads_in_one_statement_keep_independent_kinds_and_defaults(self):
        cases = (
            ('consume(std::getenv("APS5_STRING"),\n\n\n\n'
             'std::getenv("APS5_PRESENT") != nullptr);',
             {"APS5_STRING": ("string", ""), "APS5_PRESENT": ("presence", "")}),
            ('consume(std::getenv("APS5_FIRST_PRESENT") != nullptr,\n\n\n\n'
             'std::getenv("APS5_LAST_STRING"));',
             {"APS5_FIRST_PRESENT": ("presence", ""), "APS5_LAST_STRING": ("string", "")}),
            ('consume(atoi(std::getenv("APS5_COUNT")),\n\n\n\n'
             'std::getenv("APS5_OTHER_STRING"));',
             {"APS5_COUNT": ("integer", ""), "APS5_OTHER_STRING": ("string", "")}),
            ('consume(std::getenv("APS5_FALLBACK") ? 1 : 42,\n\n\n\n'
             'std::getenv("APS5_NO_DEFAULT"));',
             {"APS5_FALLBACK": ("string", "42"), "APS5_NO_DEFAULT": ("string", "")}),
            ('consume(atoi((std::puts(R"tag(;,{})tag"), std::getenv("APS5_NESTED_COUNT"))),\n'
             'std::getenv("APS5_NEXT_STRING"));',
             {"APS5_NESTED_COUNT": ("integer", ""), "APS5_NEXT_STRING": ("string", "")}),
        )
        root = self.fixture()
        source = root / "core" / "Sample.cpp"
        for text, expected in cases:
            with self.subTest(source=text):
                source.write_text(text + "\n", encoding="utf-8")
                found = env_reference.reads([root / "core"])
                self.assertEqual(set(found), set(expected))
                for name, classification in expected.items():
                    self.assertEqual(found[name][0][2:], classification)
                with contextlib.redirect_stdout(io.StringIO()) as output:
                    self.assertEqual(env_reference.main(["--root", str(root / "core"), "--table"]), 0)
                for name, (kind, default) in expected.items():
                    self.assertIn(f"| `{name}` | {kind} |", output.getvalue())
                    self.assertIn(f"| {default} |", output.getvalue())

    def test_whitespace_before_parentheses_preserves_names_kinds_and_defaults(self):
        root = self.fixture()
        source = root / "core" / "Sample.cpp"
        expected = env_reference.reads([root / "core"])
        for separator in (" ", "\t", " \t "):
            with self.subTest(separator=separator):
                source.write_text(CODE.replace("(", separator + "("), encoding="utf-8")
                self.assertEqual(env_reference.reads([root / "core"]), expected)

    def test_reader_and_parenthesis_on_separate_lines_keep_line_numbers_and_kinds(self):
        root = self.fixture()
        source = root / "core" / "Sample.cpp"
        source.write_text('auto a = !std::getenv\n    ("APS5_PRESENT");\n'
                          'auto b = _wtoi(_wgetenv\n    (L"ANYPS5_INTEGER"));\n', encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertEqual(set(found), {"APS5_PRESENT", "ANYPS5_INTEGER"})
        self.assertEqual(found["APS5_PRESENT"], [(source.as_posix(), 1, "presence", "")])
        self.assertEqual(found["ANYPS5_INTEGER"], [(source.as_posix(), 3, "integer", "")])

    def test_check_and_table_are_mutually_exclusive(self):
        errors = io.StringIO()
        with contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as raised:
            env_reference.main(["--check", "--table", "--root", "nonexistent"])
        self.assertEqual(raised.exception.code, 2)
        self.assertIn("not allowed with argument", errors.getvalue())

    def test_check_and_header_run_together_and_share_one_scan(self):
        found = {"APS5_A": [("core/A.cpp", 1, "string", "")]}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "core"
            root.mkdir()
            doc = Path(directory) / "ENVIRONMENT.md"
            header = Path(directory) / "Names.hpp"
            header.write_text('inline constexpr BootFeatureSwitch Names[] = {\n    {"APS5_A", "string"},\n};\n', encoding="utf-8")
            cases = (("", '    {"APS5_A", "string"},', 1, "APS5_A is read at core/A.cpp:1 but has no row"),
                     ("| Name | Kind |\n|------|------|\n| `APS5_A` | string |\n", "", 1, "APS5_A is read at core/A.cpp:1 but is not listed"),
                     ("| Name | Kind |\n|------|------|\n| `APS5_A` | string |\n", '    {"APS5_A", "string"},', 0, "1 name(s), all listed"))
            for doc_text, header_row, code, message in cases:
                with self.subTest(doc_text=bool(doc_text), header_row=bool(header_row)):
                    doc.write_text(doc_text, encoding="utf-8")
                    header.write_text("inline constexpr BootFeatureSwitch Names[] = {\n" + header_row + "\n};\n", encoding="utf-8")
                    with mock.patch.object(env_reference, "reads", return_value=found) as scan, contextlib.redirect_stdout(io.StringIO()) as output:
                        result = env_reference.main(["--check", "--header", str(header), "--doc", str(doc), "--root", str(root)])
                    self.assertEqual(result, code)
                    self.assertIn(message, output.getvalue())
                    scan.assert_called_once()

    def test_table_and_header_are_rejected_explicitly(self):
        errors = io.StringIO()
        with contextlib.redirect_stderr(errors), self.assertRaises(SystemExit) as raised:
            env_reference.main(["--table", "--header", "Names.hpp"])
        self.assertEqual(raised.exception.code, 2)
        self.assertIn("--header cannot be combined with --table", errors.getvalue())

    def test_main_check_rejects_an_undocumented_spaced_read(self):
        root = self.fixture()
        (root / "core" / "Sample.cpp").write_text('auto value = !std::getenv \t("APS5_UNDOCUMENTED");\n', encoding="utf-8")
        doc = root / "ENVIRONMENT.md"
        doc.write_text("", encoding="utf-8")
        with contextlib.redirect_stdout(io.StringIO()) as out:
            code = env_reference.main(["--check", "--root", str(root / "core"), "--doc", str(doc)])
        self.assertEqual(code, 1)
        self.assertIn("APS5_UNDOCUMENTED is read", out.getvalue())
        self.assertNotIn("all documented", out.getvalue())

    def test_negated_spaced_getenv_is_a_presence_read(self):
        root = self.fixture()
        (root / "core" / "Sample.cpp").write_text('auto a = !std::getenv ("APS5_PRESENT");\n'
                                                  'auto b = !_wgetenv\t(L"ANYPS5_PRESENT");\n', encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertEqual(set(found), {"APS5_PRESENT", "ANYPS5_PRESENT"})
        self.assertEqual([sites[0][2] for sites in found.values()], ["presence", "presence"])

    def test_spacing_does_not_change_literal_parentheses_in_a_custom_prefix(self):
        for separator in ("", " ", "\t"):
            with self.subTest(separator=separator):
                source = f'getenv{separator}("CUSTOM(NAME"); getenv{separator}("CUSTOM (WRONG");'
                found = env_reference.line_reads(source, ("CUSTOM(",))
                self.assertEqual([match.group("name") for _, match in found], ["CUSTOM(NAME"])

    def test_multiline_reads_keep_line_numbers_and_do_not_duplicate(self):
        root = self.fixture()
        source = root / "core" / "Sample.cpp"
        source.write_text(
            'auto a = std::getenv("APS5_SINGLE");\n'
            'auto b = std::getenv(\n'
            '    "APS5_MULTI");\n'
            'auto c = EnvInt(\n'
            '\n'
            '    "APS5_INT", 42);\n'
            'auto d = std::getenv("APS5_SINGLE");\n',
            encoding="utf-8"
        )

        found = env_reference.reads([root / "core"])

        self.assertEqual(
            set(found),
            {"APS5_SINGLE", "APS5_MULTI", "APS5_INT"}
        )
        self.assertEqual(
            [site[1] for site in found["APS5_SINGLE"]], [1, 7]
        )
        self.assertEqual(
            [site[1] for site in found["APS5_MULTI"]], [2]
        )
        self.assertEqual(
            [site[1] for site in found["APS5_INT"]], [4]
        )
        self.assertEqual(
            found["APS5_INT"][0][2:], ("integer", "42")
        )

    def test_table_escapes_a_pipe_in_the_filename(self):
        out = io.StringIO()
        env_reference.table({"APS5_TEST": [("core/A|B.cpp", 1, "presence", "unset")]}, out)
        self.assertIn("| `APS5_TEST` | presence | `core/A\\|B.cpp` | unset | |\n", out.getvalue())

    def test_table_keeps_a_plain_filename_unchanged(self):
        out = io.StringIO()
        env_reference.table({"APS5_TEST": [("core/Sample.cpp", 1, "presence", "unset")]}, out)
        self.assertEqual(out.getvalue(),
                         "### core/Sample.cpp\n\n"
                         "| Name | Kind | Source | Default | Description |\n"
                         "|------|------|--------|---------|-------------|\n"
                         "| `APS5_TEST` | presence | `core/Sample.cpp` | unset | |\n\n")

    def test_table_preserves_backslashes_in_code_and_plain_cells(self):
        out = io.StringIO()
        env_reference.table({"APS5_TEST": [(r"core/A\|B.cpp", 1, r"a\b", r"c\|d")]}, out)
        self.assertIn(r"| `APS5_TEST` | a\\b | `core/A\\|B.cpp` | c\\\|d | |" + "\n", out.getvalue())

    def test_table_escapes_pipes_in_every_populated_column(self):
        out = io.StringIO()
        env_reference.table({"APS5_A|B": [("core/A|B.cpp", 1, "a|b", "c|d")]}, out)
        self.assertIn(r"| `APS5_A\|B` | a\|b | `core/A\|B.cpp` | c\|d | |" + "\n", out.getvalue())

    def test_table_normalizes_newlines_in_cells(self):
        out = io.StringIO()
        env_reference.table({"APS5_A\nB": [("core/A\r\nB.cpp", 1, "a\rb", "c\nd")]}, out)
        self.assertIn("| `APS5_A B` | a b | `core/A B.cpp` | c d | |\n", out.getvalue())

    def test_the_default_prefixes_cover_both(self):
        root = self.fixture()
        found = env_reference.reads([root / "core"])
        self.assertTrue(found)
        self.assertTrue([name for name in found if name.startswith("APS5_")])
        self.assertTrue([name for name in found if name.startswith("ANYPS5_")])

    def test_reads_fails_on_a_source_file_it_cannot_decode(self):
        root = self.fixture()
        (root / "core" / "Latin.cpp").write_bytes(b'static const char* s = "caf\xe9";\n')
        with self.assertRaises(ValueError) as raised:
            env_reference.reads([root / "core"], BOTH)
        self.assertIn("Latin.cpp", str(raised.exception))
        stderr = io.StringIO()
        with contextlib.redirect_stderr(stderr):
            code = env_reference.main(["--check", "--doc", str(root / "missing.md"), "--root", str(root / "core")])
        self.assertEqual(code, 1)
        self.assertIn("cannot read", stderr.getvalue())
        self.assertIn("Latin.cpp", stderr.getvalue())

    def test_check_passes_when_every_read_name_has_a_row(self):
        root = self.fixture()
        found = env_reference.reads([root / "core"])
        doc = root / "ENVIRONMENT.md"
        doc.write_text("\n".join("| `%s` |" % name for name in found), encoding="utf-8")
        out = io.StringIO()
        self.assertEqual(env_reference.check(found, doc, env_reference.PREFIXES, out), 0)

    def test_check_reports_a_read_name_without_a_row(self):
        root = self.fixture()
        found = env_reference.reads([root / "core"])
        doc = root / "ENVIRONMENT.md"
        doc.write_text("| `APS5_PROFILE_DRAW` |", encoding="utf-8")
        out = io.StringIO()
        self.assertEqual(env_reference.check(found, doc, env_reference.PREFIXES, out), 1)
        self.assertIn("APS5_TRACE_GPU", out.getvalue())
        self.assertIn("has no row", out.getvalue())

    def test_check_reports_a_row_the_code_no_longer_reads(self):
        root = self.fixture()
        found = env_reference.reads([root / "core"])
        doc = root / "ENVIRONMENT.md"
        names = ["| `%s` |" % name for name in found] + ["| `APS5_REMOVED` |"]
        doc.write_text("\n".join(names), encoding="utf-8")
        out = io.StringIO()
        self.assertEqual(env_reference.check(found, doc, env_reference.PREFIXES, out), 1)
        self.assertIn("APS5_REMOVED", out.getvalue())
        self.assertIn("no longer reads", out.getvalue())

    def test_check_counts_only_the_first_cell_of_a_row_as_documented(self):
        root = self.fixture()
        found = env_reference.reads([root / "core"])
        rows = ["| `%s` | presence | `core/Sample.cpp` |  | see `APS5_OLD_NAME` |" % name
                for name in sorted(found) if name != "APS5_TRACE_GPU"]
        rows.append("| `APS5_GONE` | presence | `core/Gone.cpp` |  | like `APS5_TRACE_GPU` |")
        doc = root / "ENVIRONMENT.md"
        doc.write_text("Set `APS5_INTRO` first.\n\n" + "\n".join(rows) + "\n", encoding="utf-8")
        out = io.StringIO()
        self.assertEqual(env_reference.check(found, doc, env_reference.PREFIXES, out), 1)
        self.assertEqual(out.getvalue().splitlines()[:-1], [
            "error: APS5_TRACE_GPU is read at %s but has no row in %s" % (
                ":".join(map(str, found["APS5_TRACE_GPU"][0][:2])), doc),
            "error: APS5_GONE has a row in %s but the code no longer reads it" % doc,
        ])

    def test_check_ignores_environment_rows_inside_markdown_fences(self):
        found = {"APS5_A": [("core/A.cpp", 1, "string", "")], "APS5_B": [("core/B.cpp", 2, "string", "")]}
        with tempfile.TemporaryDirectory() as directory:
            doc = Path(directory) / "ENVIRONMENT.md"
            doc.write_text("~~~markdown\n| `APS5_A` | string |\n~~~~\n| `APS5_B` | string |\n", encoding="utf-8")
            out = io.StringIO()
            self.assertEqual(env_reference.check(found, doc, BOTH, out), 1)
            self.assertIn("APS5_A is read at core/A.cpp:1 but has no row", out.getvalue())
            self.assertIn("1 name(s) undocumented, 0 stale", out.getvalue())
            self.assertNotIn("APS5_B is read", out.getvalue())

    def test_a_name_followed_by_a_line_break_is_not_a_row(self):
        pattern = env_reference.documented_pattern(env_reference.PREFIXES)
        self.assertEqual(pattern.findall("| `APS5_A` |\n|\t`APS5_B`\t| x |\n| `APS5_C`\n| x |\n|\n`APS5_D` |\n"),
                         ["APS5_A", "APS5_B"])

    def test_reads_resolve_a_string_constant_passed_to_a_reader(self):
        root = self.fixture()
        (root / "core" / "Fallback.hpp").write_text(
            'static constexpr const char* FALLBACK_ENV = "APS5_FALLBACK_DB";\n', encoding="utf-8")
        (root / "core" / "Fallback.cpp").write_text(
            '#include "Fallback.hpp"\n'
            "static float gain() {\n"
            "    const char* text = std::getenv(FALLBACK_ENV);\n"
            "    return text ? 1.0f : 0.0f;\n"
            "}\n", encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertIn("APS5_FALLBACK_DB", found)
        self.assertEqual(found["APS5_FALLBACK_DB"], [(
            (root / "core" / "Fallback.cpp").as_posix(), 3, "string", "")])

    def test_reads_resolve_a_character_array_constant_passed_to_a_reader(self):
        declarations = {
            "APS5_CONSTEXPR_ARRAY": 'constexpr char NAME[] = "APS5_CONSTEXPR_ARRAY";\n',
            "APS5_CONST_ARRAY": 'static const char NAME [16] = "APS5_CONST_ARRAY";\n',
            "APS5_WIDE_ARRAY": 'constexpr const wchar_t NAME[] = L"APS5_WIDE_ARRAY";\n',
        }
        for name, declaration in declarations.items():
            with self.subTest(name=name):
                root = self.fixture()
                (root / "core" / "Array.cpp").write_text(
                    declaration + "bool on() { return std::getenv(NAME) != nullptr; }\n", encoding="utf-8")
                found = env_reference.reads([root / "core"])
                self.assertIn(name, found)
                self.assertEqual([read[:2] for read in found[name]], [((root / "core" / "Array.cpp").as_posix(), 2)])

    def test_reads_resolve_a_constant_passed_to_read_variable(self):
        root = self.fixture()
        (root / "core" / "LogLimits.cpp").write_text(
            'constexpr const char KeepName[] = "APS5_LOG_LIMIT_KEEP";\n'
            "bool keep(std::string& text) {\n"
            "    const bool set = ReadVariable(KeepName, text);\n"
            "    return set;\n"
            "}\n", encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertEqual(found.get("APS5_LOG_LIMIT_KEEP"), [(
            (root / "core" / "LogLimits.cpp").as_posix(), 3, "string", "")])

    def test_a_parameter_with_a_constant_name_is_not_a_read_of_that_constant(self):
        root = self.fixture()
        (root / "core" / "Names.hpp").write_text('static constexpr const char* MODE = "APS5_REAL_MODE";\n', encoding="utf-8")
        (root / "core" / "Reader.cpp").write_text(
            '#include "Names.hpp"\n'
            "const char* read(const char* MODE) { return std::getenv(MODE); }\n", encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertNotIn("APS5_REAL_MODE", found)

    def test_a_local_with_a_non_literal_initializer_is_not_a_read_of_that_constant(self):
        root = self.fixture()
        (root / "core" / "Names.hpp").write_text('static constexpr const char* MODE = "APS5_REAL_MODE";\n', encoding="utf-8")
        (root / "core" / "Other.cpp").write_text(
            '#include "Names.hpp"\n'
            "const char* pick() { const char* MODE = dynamic_name(); return std::getenv(MODE); }\n", encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertNotIn("APS5_REAL_MODE", found)

    def test_a_local_with_a_concatenated_literal_is_not_a_read_of_that_constant(self):
        for local in ('const char* MODE = "APS5_LOCAL_" "MODE";', 'const char MODE[] = "APS5_LOCAL_" "MODE";',
                      'static const char MODE [16] = "APS5_LOCAL_" "MODE";'):
            with self.subTest(local=local):
                root = self.fixture()
                (root / "core" / "Names.hpp").write_text('static constexpr const char* MODE = "APS5_REAL_MODE";\n',
                                                          encoding="utf-8")
                (root / "core" / "Other.cpp").write_text(
                    '#include "Names.hpp"\n'
                    f"const char* pick() {{ {local} return std::getenv(MODE); }}\n", encoding="utf-8")
                found = env_reference.reads([root / "core"])
                self.assertNotIn("APS5_REAL_MODE", found)

    def test_a_constant_whose_initializer_ends_on_the_next_line_is_read(self):
        for declaration in ('static const char* NAME = "APS5_SPLIT_NAME"\n;', 'static const char NAME[] =\n    "APS5_SPLIT_NAME";',
                            'static const char NAME[\n16] = "APS5_SPLIT_NAME";'):
            with self.subTest(declaration=declaration):
                root = self.fixture()
                (root / "core" / "Split.cpp").write_text(
                    f"{declaration}\n"
                    "const char* value = std::getenv(NAME);\n", encoding="utf-8")
                found = env_reference.reads([root / "core"])
                self.assertIn("APS5_SPLIT_NAME", found)

    def test_a_local_array_with_a_long_extent_is_a_constant(self):
        body = ("const char* pick() {\n    static const char NAME[\n" + " " * 64 + "32] = \"APS5_LOCAL_NAME\";\n"
                "    return std::getenv(NAME);\n}\n")
        root = self.fixture()
        (root / "core" / "Local.cpp").write_text(body, encoding="utf-8")
        self.assertIn("APS5_LOCAL_NAME", env_reference.reads([root / "core"]))
        root = self.fixture()
        (root / "core" / "Names.hpp").write_text('static const char NAME[] = "APS5_HEADER_NAME";\n', encoding="utf-8")
        (root / "core" / "Other.cpp").write_text('#include "Names.hpp"\n' + body, encoding="utf-8")
        self.assertNotIn("APS5_HEADER_NAME", env_reference.reads([root / "core"]))

    def test_a_member_array_assignment_is_not_a_constant(self):
        for target in ("config.MODE[0]", "config->MODE[0]", "Config::MODE[0]"):
            with self.subTest(target=target):
                root = self.fixture()
                (root / "core" / "Names.hpp").write_text('static const char MODE[] = "APS5_REAL_MODE";\n', encoding="utf-8")
                (root / "core" / "Other.cpp").write_text(
                    '#include "Names.hpp"\n'
                    f'void set() {{ {target} = "APS5_OTHER_MODE"; }}\n'
                    "const char* value = std::getenv(MODE);\n", encoding="utf-8")
                found = env_reference.reads([root / "core"])
                self.assertIn("APS5_REAL_MODE", found)
                self.assertNotIn("APS5_OTHER_MODE", found)

    def test_a_commented_out_declaration_is_not_a_constant(self):
        root = self.fixture()
        (root / "core" / "Comment.hpp").write_text('// static constexpr const char* NAME = "APS5_COMMENT_ONLY";\n', encoding="utf-8")
        (root / "core" / "Use.cpp").write_text(
            '#include "Comment.hpp"\n'
            "const char* read(const char* NAME) { return std::getenv(NAME); }\n", encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertNotIn("APS5_COMMENT_ONLY", found)

    def test_a_constant_from_an_included_header_is_read(self):
        root = self.fixture()
        (root / "core" / "Api.hpp").write_text('static constexpr const char* API = "APS5_API_NAME";\n', encoding="utf-8")
        (root / "core" / "Use.cpp").write_text(
            '#include "Api.hpp"\n'
            "const char* value = std::getenv(API);\n", encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertEqual(found["APS5_API_NAME"][0][1], 2)

    def test_a_constant_from_a_header_that_is_not_included_is_not_read(self):
        root = self.fixture()
        (root / "core" / "Unrelated.hpp").write_text('static constexpr const char* FAR = "APS5_FAR_NAME";\n', encoding="utf-8")
        (root / "core" / "Use.cpp").write_text("const char* value = std::getenv(FAR);\n", encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertNotIn("APS5_FAR_NAME", found)

    def test_reads_ignore_a_constant_name_bound_to_two_names(self):
        root = self.fixture()
        (root / "core" / "First.hpp").write_text(
            'static constexpr const char* NAME = "APS5_FIRST";\n', encoding="utf-8")
        (root / "core" / "Second.hpp").write_text(
            'static constexpr const char* NAME = "APS5_SECOND";\n', encoding="utf-8")
        (root / "core" / "Read.cpp").write_text(
            "const char* value = std::getenv(NAME);\n", encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertNotIn("APS5_FIRST", found)
        self.assertNotIn("APS5_SECOND", found)

    def test_reads_ignore_a_constant_outside_the_prefixes_and_an_unused_constant(self):
        root = self.fixture()
        (root / "core" / "Other.hpp").write_text(
            'static constexpr const char* OTHER = "PATH_LIKE";\n'
            'static constexpr const char* UNUSED = "APS5_UNUSED";\n', encoding="utf-8")
        (root / "core" / "Read.cpp").write_text(
            "const char* value = std::getenv(OTHER);\n", encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertNotIn("PATH_LIKE", found)
        self.assertNotIn("APS5_UNUSED", found)

    def test_check_passes_for_a_constant_read_that_has_a_row(self):
        root = self.fixture()
        (root / "core" / "Fallback.hpp").write_text(
            'static constexpr const char* FALLBACK_ENV = "APS5_FALLBACK_DB";\n', encoding="utf-8")
        (root / "core" / "Fallback.cpp").write_text(
            '#include "Fallback.hpp"\n'
            "const char* text = std::getenv(FALLBACK_ENV);\n", encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertIn("APS5_FALLBACK_DB", found)
        doc = root / "ENVIRONMENT.md"
        doc.write_text("\n".join("| `%s` |" % name for name in found), encoding="utf-8")
        out = io.StringIO()
        self.assertEqual(env_reference.check(found, doc, env_reference.PREFIXES, out), 0)

    def test_check_fails_when_the_document_is_missing(self):
        root = self.fixture()
        found = env_reference.reads([root / "core"])
        out = io.StringIO()
        self.assertEqual(
            env_reference.check(found, root / "missing.md", env_reference.PREFIXES, out), 1)
        self.assertIn("cannot read", out.getvalue())

    def test_ancestor_directory_named_in_skip_does_not_suppress_root_scan(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        core = Path(directory.name) / "build" / "checkout" / "core"
        (core / "3rdparty").mkdir(parents=True)
        (core / "Sample.cpp").write_text('static bool a = IsEnvironmentSet("APS5_TRACE_GPU");\n', encoding="utf-8")
        (core / "3rdparty" / "Ignored.cpp").write_text('static bool b = IsEnvironmentSet("APS5_IGNORED");\n', encoding="utf-8")
        self.assertEqual(set(env_reference.reads([core], BOTH)), {"APS5_TRACE_GPU"})

    def test_main_reconfigures_streams_for_unicode_report_paths(self):
        class Stream:
            def __init__(self):
                self.encoding = "ascii"
                self.errors = "strict"
                self.text = ""

            def reconfigure(self, encoding=None, errors=None):
                self.encoding = encoding
                self.errors = errors

            def write(self, text):
                text.encode(self.encoding, self.errors)
                self.text += text
                return len(text)

            def flush(self):
                pass

        root = self.fixture() / "source-Ж"
        root.mkdir()
        core = root / "core"
        core.mkdir()
        (core / "Sample.cpp").write_text('static bool a = std::getenv("APS5_TRACE_GPU") != nullptr;\n', encoding="utf-8")
        out, err = Stream(), Stream()
        with mock.patch.object(env_reference.sys, "stdout", out), mock.patch.object(env_reference.sys, "stderr", err):
            self.assertEqual(env_reference.main(["--root", str(core)]), 0)
        self.assertEqual((out.encoding, out.errors), ("utf-8", "backslashreplace"))
        self.assertEqual((err.encoding, err.errors), ("utf-8", "backslashreplace"))
        self.assertIn((core / "Sample.cpp").as_posix(), out.text)

    def test_main_reports_unicode_scan_root_with_non_utf8_stderr(self):
        class Stream:
            def __init__(self):
                self.encoding = "ascii"
                self.errors = "strict"
                self.text = ""

            def reconfigure(self, encoding=None, errors=None):
                self.encoding = encoding
                self.errors = errors

            def write(self, text):
                text.encode(self.encoding, self.errors)
                self.text += text
                return len(text)

            def flush(self):
                pass

        root = Path(tempfile.gettempdir()) / "missing-source-Ж"
        out, err = Stream(), Stream()
        with mock.patch.object(env_reference.sys, "stdout", out), mock.patch.object(env_reference.sys, "stderr", err):
            self.assertEqual(env_reference.main(["--root", str(root)]), 1)
        self.assertEqual((out.encoding, out.errors), ("utf-8", "backslashreplace"))
        self.assertEqual((err.encoding, err.errors), ("utf-8", "backslashreplace"))
        self.assertIn(str(root), err.text)

    def test_main_rejects_a_scan_root_that_is_not_a_directory(self):
        root = self.fixture()
        for name in ("missing", "core/Sample.cpp"):
            for flags in (["--check"], ["--table"], []):
                err = io.StringIO()
                with contextlib.redirect_stdout(io.StringIO()) as out, contextlib.redirect_stderr(err):
                    code = env_reference.main(flags + ["--doc", str(root / "ENVIRONMENT.md"), "--root", str(root / name)])
                self.assertEqual(code, 1, (name, flags))
                self.assertIn("is not a directory", err.getvalue())
                self.assertNotIn("no longer reads", out.getvalue())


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
        with patch.object(env_reference.sys, "stdout", out), patch.object(env_reference.sys, "stderr", err):
            try:
                env_reference.main(["--root", "nonexistent"])
            except SystemExit:
                pass
        self.assertEqual(out.encoding, "utf-8")
        self.assertEqual(out.errors, "backslashreplace")
        self.assertEqual(err.encoding, "utf-8")
        self.assertEqual(err.errors, "backslashreplace")


    def test_cpp_comments_raw_literals_and_characters_do_not_create_reads(self):
        root = self.fixture()
        source = root / "core" / "Sample.cpp"
        text = ('// getenv("APS5_COMMENT")\n'
                '/* getenv("APS5_BLOCK")\ncontinued */\n'
                'auto example = u8R"tag(getenv("APS5_RAW")\n)tag";\n'
                'auto real = getenv /* comment */ ("APS5_REAL");\n'
                'auto quote = \'"\'; auto other = getenv("ANYPS5_OTHER");\n'
                'auto escaped = "getenv(\\"APS5_STRING\\")";\n')
        source.write_text(text, encoding="utf-8")
        found = env_reference.reads([root / "core"])
        self.assertEqual(set(found), {"APS5_REAL", "ANYPS5_OTHER"})
        self.assertEqual(found["APS5_REAL"][0][1], 6)
        self.assertEqual(found["ANYPS5_OTHER"][0][1], 7)
        python = root / "core" / "settings.py"
        python.write_text('getenv("APS5_PYTHON")\n', encoding="utf-8")
        self.assertIn("APS5_PYTHON", env_reference.reads([root / "core"]))
    def test_closed_output_keeps_the_exit_status_without_a_traceback(self):
        class ClosedOutput(io.StringIO):
            def write(self, text):
                raise BrokenPipeError(errno.EPIPE, "Broken pipe")

        root = self.fixture()
        with contextlib.redirect_stdout(ClosedOutput()):
            self.assertEqual(env_reference.main(["--root", str(root / "core"), "--table"]), 0)


class KindOfTests(unittest.TestCase):
    def test_reader_name_decides_when_known(self):
        self.assertEqual(env_reference.kind_of("IsEnvironmentSet", "atoi("), "presence")
        self.assertEqual(env_reference.kind_of("EnvInt", ""), "integer")
        self.assertEqual(env_reference.kind_of("GetEnvironmentVariableW", "!= nullptr"), "string")

    def test_unknown_readers_use_the_surrounding_window(self):
        self.assertEqual(env_reference.kind_of("getenv", 'getenv("X") != nullptr'), "presence")
        self.assertEqual(env_reference.kind_of("getenv", "!getenv(x)"), "presence")
        self.assertEqual(env_reference.kind_of("getenv", "int v = atoi(p)"), "integer")
        self.assertEqual(env_reference.kind_of("getenv", "std::string s = p"), "string")


class LibraryOfTests(unittest.TestCase):
    def test_prx_sources_map_to_the_library_directory(self):
        self.assertEqual(env_reference.library_of("core/libs/prx/libSceFoo/src/a.cpp"), "libSceFoo")

    def test_other_core_sources_map_to_the_component(self):
        self.assertEqual(env_reference.library_of("core/loader/a.cpp"), "core/loader")
        self.assertEqual(env_reference.library_of("core/libs/x.cpp"), "core/libs")

    def test_non_core_sources_map_to_the_top_directory_or_themselves(self):
        self.assertEqual(env_reference.library_of("tools/x.py"), "tools")
        self.assertEqual(env_reference.library_of("README.md"), "README.md")


class LiteralStartTests(unittest.TestCase):
    def test_matches_assignments_of_prefixed_string_literals(self):
        pattern = env_reference.literal_start()
        for text in ('x = "APS5_FOO"', 'x="ANYPS5_BAR"', 'x = L"APS5_W"', 'x = u8"APS5_U"'):
            with self.subTest(text=text):
                self.assertIsNotNone(pattern.search(text))

    def test_ignores_other_literals_and_non_assignments(self):
        pattern = env_reference.literal_start()
        for text in ('x = "OTHER_FOO"', 'f("APS5_FOO")', 'x = APS5_FOO'):
            with self.subTest(text=text):
                self.assertIsNone(pattern.search(text))

    def test_custom_prefixes_are_escaped(self):
        pattern = env_reference.literal_start(("A.B_",))
        self.assertIsNotNone(pattern.search('x = "A.B_Z"'))
        self.assertIsNone(pattern.search('x = "AxB_Z"'))

    def test_kind_of_by_reader_and_window(self):
        import env_reference
        self.assertEqual(env_reference.kind_of("IsEnvironmentSet", ""), "presence")
        self.assertEqual(env_reference.kind_of("EnvInt", ""), "integer")
        self.assertEqual(env_reference.kind_of("GetEnvironmentVariableA", ""), "string")
        self.assertEqual(env_reference.kind_of("getenv", "p != nullptr"), "presence")
        self.assertEqual(env_reference.kind_of("getenv", "strtol(v, 0, 10)"), "integer")
        self.assertEqual(env_reference.kind_of("getenv", "use(v)"), "string")


class DefaultOfTests(unittest.TestCase):
    def test_default_of_prefers_explicit_then_ternary(self):
        import re
        import env_reference
        explicit = re.compile(r"(?P<default>\d+)").match("42")
        self.assertEqual(env_reference.default_of(explicit, ""), "42")
        plain = re.compile(r"x").match("x")
        self.assertEqual(env_reference.default_of(plain, "v ? 1 : 7"), "7")
        self.assertEqual(env_reference.default_of(plain, "no ternary"), "")
class SourceFilesTests(unittest.TestCase):
    def test_source_files_is_empty_for_a_missing_root(self):
        import env_reference
        self.assertEqual(list(env_reference.source_files(Path("/no/such/env/root"))), [])


class SourceFileFilterTests(unittest.TestCase):
    def test_reads_opens_a_source_once_across_overlapping_roots(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        source = Path(temporary.name) / "core" / "foo" / "a.cpp"
        source.parent.mkdir(parents=True)
        source.write_text('getenv("APS5_FIRST");\ngetenv("APS5_SECOND");\n', encoding="utf-8")
        original_read_text = Path.read_text
        with mock.patch.object(Path, "read_text", autospec=True, side_effect=original_read_text) as read_text:
            found = env_reference.reads([source.parents[1], source.parent])
        self.assertEqual(read_text.call_count, 1)
        self.assertEqual(read_text.call_args.args[0], source)
        self.assertEqual([site[1] for site in found["APS5_FIRST"]], [1])
        self.assertEqual([site[1] for site in found["APS5_SECOND"]], [2])

    def test_source_files_keeps_sources_outside_skipped_folders(self):
        import env_reference
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "src").mkdir()
            (root / "build").mkdir()
            (root / "a.cpp").write_text("x", encoding="utf-8")
            (root / "c.txt").write_text("x", encoding="utf-8")
            (root / "build" / "b.cpp").write_text("x", encoding="utf-8")
            (root / "src" / "d.hpp").write_text("x", encoding="utf-8")
            names = [path.name for path in env_reference.source_files(root)]
            self.assertEqual(names, ["a.cpp", "d.hpp"])

    def test_source_files_matches_path_suffix_for_leading_dot_names(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            fixtures = (
                ("Source.cpp", "APS5_SOURCE"),
                (".tracked.cpp", "APS5_TRACKED"),
                ("..cpp", "APS5_PHANTOM"),
                (".cpp", "APS5_DOTONLY"),
            )
            for filename, env_name in fixtures:
                (root / filename).write_text(f'getenv("{env_name}");\n', encoding="utf-8")
            expected_names = sorted(
                filename for filename, _ in fixtures
                if Path(filename).suffix in env_reference.EXTENSIONS
            )
            expected_env = {
                env_name for filename, env_name in fixtures
                if Path(filename).suffix in env_reference.EXTENSIONS
            }
            names = [path.name for path in env_reference.source_files(root)]
            self.assertEqual(names, expected_names)
            self.assertEqual(set(env_reference.reads([root])), expected_env)
class HelperTests(unittest.TestCase):
    def test_library_of_names_the_library_or_core_component(self):
        self.assertEqual(env_reference.library_of("core/libs/prx/libSceFoo/Export.cpp"), "libSceFoo")
        self.assertEqual(env_reference.library_of("core/kernel/x.cpp"), "core/kernel")
        self.assertEqual(env_reference.library_of("tools/env_reference.py"), "tools")

    def test_uncommented_blanks_comments_and_keeps_code_width(self):
        text = 'x = getenv("ANYPS5_A"); // ANYPS5_B\n'
        blanked = env_reference.uncommented(text)
        self.assertEqual(len(blanked), len(text))
        self.assertIn('getenv("ANYPS5_A")', blanked)
        self.assertNotIn("ANYPS5_B", blanked)

    def test_fast_cpp_scanners_match_cpp_token_on_literals_and_digit_separators(self):
        samples = [
            'int n = 1\'000\'000; auto s = u8R"d(getenv("APS5_RAW"))d"; // APS5_C\r\nauto a = getenv("APS5_OK");\n',
            'char c = L\'x\'; /* block\nAPS5_B */ auto b = _wgetenv(L"ANYPS5_W");\n',
            'int x = 0x1\'2; /* unclosed comment\nauto k = "APS5_KEEP";\n',
        ]
        for sample in samples:
            expected_cpp = env_reference.CPP_TOKEN.sub(
                lambda m: env_reference.NON_NEWLINE.sub(" ", m.group())
                if m.lastgroup in ("comment", "raw", "char") else m.group(),
                sample,
            )
            expected_blank = env_reference.CPP_TOKEN.sub(
                lambda m: m.group() if m.group("code") else " " * len(m.group()),
                sample,
            )
            expected_uncommented = env_reference.CPP_TOKEN.sub(
                lambda m: " " * len(m.group()) if m.group("comment") else m.group(),
                sample,
            )
            self.assertEqual(env_reference.cpp_reads(sample), expected_cpp)
            self.assertEqual(env_reference._blank_non_code(sample), expected_blank)
            self.assertEqual(env_reference.uncommented(sample), expected_uncommented)

    def test_unterminated_block_comment_matches_cpp_token_and_reads(self):
        samples = [
            'auto a = getenv("APS5_BEFORE"); /* unclosed getenv("APS5_AFTER")',
            '/* closed */ auto a = getenv("APS5_BEFORE"); /* unclosed // getenv("APS5_LINE")\ngetenv("APS5_AFTER")',
        ]
        for sample in samples:
            expected_cpp = env_reference.CPP_TOKEN.sub(
                lambda m: env_reference.NON_NEWLINE.sub(" ", m.group())
                if m.lastgroup in ("comment", "raw", "char") else m.group(),
                sample,
            )
            expected_blank = env_reference.CPP_TOKEN.sub(
                lambda m: m.group() if m.group("code") else " " * len(m.group()),
                sample,
            )
            expected_uncommented = env_reference.CPP_TOKEN.sub(
                lambda m: " " * len(m.group()) if m.group("comment") else m.group(),
                sample,
            )
            self.assertEqual(env_reference.cpp_reads(sample), expected_cpp)
            self.assertEqual(env_reference._blank_non_code(sample), expected_blank)
            self.assertEqual(env_reference.uncommented(sample), expected_uncommented)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "Unclosed.cpp").write_text(samples[1], encoding="utf-8")
            self.assertEqual(set(env_reference.reads([root])), {"APS5_BEFORE", "APS5_AFTER"})

    def test_anchored_line_reads_preserve_word_boundaries(self):
        text = 'foo_std::getenv("APS5_NO"); foo_wgetenv(L"APS5_NO2"); std::getenv("APS5_YES"); std::_wgetenv(L"APS5_YES2");'
        names = [m.group("name") for _, m in env_reference.line_reads(text)]
        self.assertEqual(names, ["APS5_YES", "APS5_YES2"])

    def test_list_names_writes_sorted_tab_separated_rows(self):
        found = {"ANYPS5_B": [("core/a.cpp", 3, "getenv", "1")],
                 "ANYPS5_A": [("core/b.cpp", 7, "IsEnvironmentSet", "")]}
        out = io.StringIO()
        env_reference.list_names(found, out)
        self.assertEqual(out.getvalue(),
                         "ANYPS5_A\tIsEnvironmentSet\tcore/b.cpp:7\t\n"
                         "ANYPS5_B\tgetenv\tcore/a.cpp:3\t1\n")

    def test_literal_start_matches_only_string_assignments_with_a_known_prefix(self):
        pattern = env_reference.literal_start(("ANYPS5_",))
        self.assertIsNotNone(pattern.search('name = "ANYPS5_FOO"'))
        self.assertIsNotNone(pattern.search('name = u8"ANYPS5_FOO"'))
        self.assertIsNone(pattern.search('name = "OTHER"'))
class ConstantTableTests(unittest.TestCase):
    def test_declared_constants_maps_identifiers_to_prefixed_names(self):
        text = 'static const char* kName = "ANYPS5_FOO";\nconst char* kBar = u8"APS5_BAR";\nx = "OTHER";\n'
        self.assertEqual(env_reference.declared_constants(text),
                         {"kName": {"ANYPS5_FOO"}, "kBar": {"APS5_BAR"}})

    def test_shadowed_names_lists_locals_but_not_constant_declarations(self):
        self.assertIn("count", env_reference.shadowed_names("int count = 3;\n"))
        self.assertEqual(env_reference.shadowed_names('const char* kName = "ANYPS5_A";\n'), set())
        self.assertEqual(env_reference.shadowed_names("constexpr int kX = 1;\n"), set())

    def test_statements_that_use_a_constant_do_not_shadow_it(self):
        for statement in ("return kName;", "throw kName;", "delete kName;", "else kName;", "goto kName;",
                          "co_return kName;", "co_yield kName;", "co_await kName;"):
            with self.subTest(statement=statement):
                self.assertEqual(env_reference.shadowed_names("    " + statement + "\n"), set())
        self.assertEqual(env_reference.shadowed_names("int returned = 1;\n"), {"returned"})

    def test_a_constant_returned_elsewhere_in_the_file_is_still_read(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "Trace.cpp").write_text(
                'constexpr const char* kTrace = "APS5_RETURNED_NAME";\n'
                "const char* TraceName() { return kTrace; }\n"
                "bool Tracing() { return std::getenv(kTrace) != nullptr; }\n", encoding="utf-8")
            found = env_reference.reads([root])
        self.assertEqual([read[:2] for read in found["APS5_RETURNED_NAME"]], [((root / "Trace.cpp").as_posix(), 3)])

    def test_identifier_reads_resolves_a_single_known_constant_only(self):
        reads = env_reference.identifier_reads("getenv(kName)", {"kName": {"ANYPS5_A"}}, set())
        self.assertEqual([kind for kind, _ in reads], ["getenv"])
        self.assertEqual(env_reference.identifier_reads("getenv(kName)", {"kName": {"ANYPS5_A", "ANYPS5_B"}}, set()), [])
        self.assertEqual(env_reference.identifier_reads("getenv(kName)", {"kName": {"ANYPS5_A"}}, {"kName"}), [])

    def test_textual_header_extensions_are_included_in_standalone_reads(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "core").mkdir()
            (root / "core" / "Table.inc").write_text('SwitchOn("APS5_INC_READ");\n', encoding="utf-8")
            (root / "core" / "Impl.tpp").write_text('SwitchOn("APS5_TPP_READ");\n', encoding="utf-8")
            found = env_reference.reads([root / "core"], BOTH)
        self.assertEqual(set(found), {"APS5_INC_READ", "APS5_TPP_READ"})

    def test_environment_number_accepts_one_or_two_arguments(self):
        text = (
            'auto a = EnvironmentNumber("APS5_ONE_ARG");\n'
            'auto b = EnvironmentNumber("APS5_LITERAL_DEFAULT", 256);\n'
            'auto c = EnvironmentNumber("APS5_EXPR_DEFAULT", options.commitChunk);\n'
        )
        matches = {m.group("name"): (r, env_reference.default_of(m, text, r)) for r, m in env_reference.line_reads(text)}
        self.assertEqual(matches, {
            "APS5_ONE_ARG": ("EnvironmentNumber", ""),
            "APS5_LITERAL_DEFAULT": ("EnvironmentNumber", "256"),
            "APS5_EXPR_DEFAULT": ("EnvironmentNumber", ""),
        })

    def test_read_variable_resolves_literal_and_constant_names(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "Log.cpp").write_text(
                'constexpr const char MaxBytesName[] = "ANYPS5_LOG_MAX_BYTES";\n'
                'void ReadLimits(std::string& text) {\n'
                '    ReadVariable(MaxBytesName, text);\n'
                '    ReadVariable("ANYPS5_LOG_DIRECT", text);\n'
                '}\n',
                encoding="utf-8",
            )
            found = env_reference.reads([root], BOTH)
        self.assertEqual(set(found), {"ANYPS5_LOG_MAX_BYTES", "ANYPS5_LOG_DIRECT"})
        self.assertEqual(found["ANYPS5_LOG_MAX_BYTES"][0][2], "string")

    def test_block_local_constant_read_is_not_hidden_by_parameter_in_another_function(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "Cache.cpp").write_text(
                'void Helper(const char* name) { (void)name; }\n'
                'void SaveInterval() {\n'
                '    constexpr auto name = "APS5_LOCAL_INTERVAL";\n'
                '    if (std::getenv(name) != nullptr) {}\n'
                '}\n',
                encoding="utf-8",
            )
            found = env_reference.reads([root], BOTH)
        self.assertEqual(set(found), {"APS5_LOCAL_INTERVAL"})

    def test_local_getenv_lambda_wrapper_reads_its_literal_calls(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "Service.cpp").write_text(
                'bool Requested() {\n'
                '    const auto enabled = [](const char* name) {\n'
                '        const char* value = std::getenv(name);\n'
                '        return value != nullptr && value[0] != 0;\n'
                '    };\n'
                '    return enabled("APS5_WRAPPER_A") || enabled("APS5_WRAPPER_B");\n'
                '}\n'
                'void Unrelated() { enabled("APS5_OUTSIDE_SCOPE"); }\n',
                encoding="utf-8",
            )
            found = env_reference.reads([root], BOTH)
        self.assertEqual(set(found), {"APS5_WRAPPER_A", "APS5_WRAPPER_B"})


class EnvironmentConflictTests(unittest.TestCase):
    def test_conflicts_cli_reports_different_explicit_defaults_with_locations(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        root = Path(temporary.name)
        first = root / "core" / "libs" / "prx" / "libSceFirst" / "One.cpp"
        second = root / "core" / "libs" / "prx" / "libSceSecond" / "Two.cpp"
        first.parent.mkdir(parents=True)
        second.parent.mkdir(parents=True)
        first.write_text('kibSetting("APS5_SHARED", 1);\n', encoding="utf-8")
        second.write_text('kibSetting("APS5_SHARED", 4);\n', encoding="utf-8")
        with contextlib.redirect_stdout(io.StringIO()) as output:
            code = env_reference.main(["--conflicts", "--root", str(root / "core")])
        self.assertEqual(code, 1)
        text = output.getvalue()
        self.assertIn(f"{first.as_posix()}:1 (1)", text)
        self.assertIn(f"{second.as_posix()}:1 (4)", text)
        self.assertIn("APS5_SHARED has conflicting explicit defaults", text)

    def test_conflicts_cli_ignores_equal_and_unknown_defaults(self):
        found = {"APS5_SHARED": [
            ("core/One.cpp", 1, "integer", "1"),
            ("core/Two.cpp", 2, "integer", "1"),
            ("core/Three.cpp", 3, "integer", ""),
        ]}
        output = io.StringIO()
        self.assertEqual(env_reference.report_conflicts(found, output), 0)
        self.assertEqual(output.getvalue(), "No conflicting environment kinds or explicit defaults\n")

    def test_conflicts_cli_reports_kind_differences(self):
        found = {"APS5_SHARED": [
            ("core/One.cpp", 1, "integer", ""),
            ("core/Two.cpp", 2, "presence", ""),
        ]}
        output = io.StringIO()
        self.assertEqual(env_reference.report_conflicts(found, output), 1)
        self.assertIn("core/One.cpp:1 (integer)", output.getvalue())
        self.assertIn("core/Two.cpp:2 (presence)", output.getvalue())


if __name__ == "__main__":
    unittest.main()
