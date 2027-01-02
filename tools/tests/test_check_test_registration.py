import os
import subprocess
import tempfile
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import check_test_registration


class CheckTestRegistrationTests(unittest.TestCase):
    def test_cache_decode_errors_name_the_cache(self):
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory) / "CMakeCache.txt"
            cache.write_bytes(b"\xff\xfe")
            for function in (check_test_registration.ninja, check_test_registration.skipped_libraries,
                             check_test_registration.source_directory):
                with self.subTest(function=function.__name__), self.assertRaises(ValueError) as caught:
                    function(directory)
                self.assertIn(str(cache), str(caught.exception))

    def test_cpp_source_blanks_comments_and_keeps_line_breaks(self):
        text = "int a; // note\n/* block */ int b;\n"
        masked = check_test_registration.cpp_source(text)
        self.assertIn("int a;", masked)
        self.assertIn("int b;", masked)
        self.assertNotIn("note", masked)
        self.assertNotIn("block", masked)
        self.assertEqual(masked.count("\n"), text.count("\n"))

    def test_cpp_source_masks_strings_unless_kept(self):
        text = 'const char* s = "ANYPS5_X";\n'
        self.assertNotIn("ANYPS5_X", check_test_registration.cpp_source(text))
        self.assertIn("ANYPS5_X", check_test_registration.cpp_source(text, keep_strings=True))

    def test_is_disabled_accepts_on_spellings_only(self):
        for value in ("1", "ON", "on", "Yes", "true", "Y"):
            self.assertTrue(check_test_registration.is_disabled(value), value)
        for value in ("0", "OFF", "", "NO", None):
            self.assertFalse(check_test_registration.is_disabled(value), value)

    def test_disabled_value_replace_and_unresolved_variables(self):
        self.assertEqual(check_test_registration.disabled_value((None, False), "replace", "ON"), ("ON", True))
        self.assertEqual(check_test_registration.disabled_value((None, False), "replace", "${SOME_VAR}"), (None, False))

    def test_commands_parses_add_test_and_skips_comments(self):
        content = 'add_test(NAME t COMMAND "a b" x) # add_test(no)\n'
        self.assertEqual(list(check_test_registration.commands(content)), [("add_test", ["NAME", "t", "COMMAND", "a b", "x"])])

    def test_commands_rejects_unterminated_command(self):
        with self.assertRaises(ValueError):
            list(check_test_registration.commands("add_test(t x"))

    def test_disabled_properties_reads_set_tests_properties(self):
        found = list(check_test_registration.disabled_properties(
            "set_tests_properties", ["a", "b", "PROPERTIES", "DISABLED", "ON", "TIMEOUT", "5"]))
        self.assertEqual(found, [(["a", "b"], "replace", "ON")])

    def test_disabled_properties_set_property_append_mode(self):
        found = list(check_test_registration.disabled_properties(
            "set_property", ["TEST", "a", "APPEND", "PROPERTY", "DISABLED", "ON"]))
        self.assertEqual(found, [(["a"], "append", "ON")])
        self.assertEqual(list(check_test_registration.disabled_properties(
            "set_property", ["TEST", "a", "PROPERTY", "TIMEOUT", "5"])), [])

    def test_disabled_value_append_joins_with_semicolon(self):
        self.assertEqual(check_test_registration.disabled_value(("0", False), "append", "ON"), ("0;ON", False))
        self.assertEqual(check_test_registration.disabled_value(("", False), "append", "ON"), ("ON", True))
        self.assertEqual(check_test_registration.disabled_value((None, False), "append", "ON"), (None, False))

    def test_workflow_run_lines_yields_inline_and_block_runs(self):
        content = (
            "jobs:\n  build:\n    steps:\n"
            "      - run: python3 a.py\n"
            "      - name: x\n        run: |\n          python3 b.py\n          echo hi\n"
            "      - name: y\n        env:\n          run: nope\n"
        )
        lines = [line.strip() for line in check_test_registration.workflow_run_lines(content)]
        self.assertEqual(lines, ["python3 a.py", "python3 b.py", "echo hi"])

    def test_workflow_run_lines_decodes_yaml_quoted_scalars(self):
        cases = {
            r'"python3 test_a.py\npython3 test_b.py"': "python3 test_a.py\npython3 test_b.py",
            r'"echo \\n"': r"echo \n",
            r'"python3\x20test_a.py \u0041Tests"': "python3 test_a.py ATests",
            r'"echo \"caf\u00e9\U0001f600\"" # scalar comment': 'echo "caf\u00e9\U0001f600"',
            '"echo café😀"': "echo café😀",
            "'python3 test_a.py ''ATests'''": "python3 test_a.py 'ATests'",
            r'"echo \0\a\b\t\n\v\f\r\e\ \"\/\\\N\_\L\P"': 'echo \0\a\b\t\n\v\f\r\x1b "/\\\x85\xa0\u2028\u2029',
        }
        for scalar, expected in cases.items():
            with self.subTest(scalar=scalar):
                content = f"jobs:\n  t:\n    steps:\n      - run: {scalar}\n"
                self.assertEqual(list(check_test_registration.workflow_run_lines(content)), [expected])
        for scalar in (r'"python3 test_a.py\q"', '"python3 test_a.py" trailing', '"python3 test_a.py'):
            with self.subTest(scalar=scalar):
                content = f"jobs:\n  t:\n    steps:\n      - run: {scalar}\n"
                self.assertEqual(list(check_test_registration.workflow_run_lines(content)), [])

    def test_workflow_scalars_leave_non_yaml_escapes_unchanged(self):
        command = r"python3 test_a.py\npython3 test_b.py"
        for scalar in (command, f"'{command}'"):
            with self.subTest(scalar=scalar):
                content = f"jobs:\n  t:\n    steps:\n      - run: {scalar}\n"
                self.assertEqual(list(check_test_registration.workflow_run_lines(content)), [command])
        content = f"jobs:\n  t:\n    steps:\n      - run: |\n          {command}\n"
        self.assertEqual([line.strip() for line in check_test_registration.workflow_run_lines(content)], [command])

    def test_workflow_commands_preserve_quoted_newlines(self):
        commands = ["python3 test_a.py ATests", "python3 test_b.py"]
        self.assertEqual(list(check_test_registration.workflow_commands("\n".join(commands))), commands)
        command = "printf 'python3 test_a.py\npython3 test_b.py'"
        self.assertEqual(list(check_test_registration.workflow_commands(command)), [command])
        line = "python3 test_a.py ATests # python3 test_c.py\npython3 test_b.py"
        self.assertEqual([command.strip() for command in check_test_registration.workflow_commands(line) if command.strip()],
                         commands)
        command = "echo python3\u2028test_a.py\u2029test_b.py"
        self.assertEqual(list(check_test_registration.workflow_commands(command)), [command])
        command = 'python3 test_a.py -k "one\'two" \\\n-k "three\'four"'
        self.assertEqual(list(check_test_registration.workflow_script_invocations(command)),
                         [["test_a.py", "-k", "one'two", "-k", "three'four"]])
        command = 'python3 "test_\\\na.py"'
        self.assertEqual(list(check_test_registration.workflow_script_invocations(command)), [["test_a.py"]])
        command = "pyth\\\non3 test_a.py"
        self.assertEqual(list(check_test_registration.workflow_script_invocations(command)), [["test_a.py"]])
        command = "python3 'test_\\\na.py'"
        self.assertEqual(list(check_test_registration.workflow_script_invocations(command)), [])

    def test_workflow_redirections_use_bash_whitespace(self):
        for character in ("\r", "\v", "\f", "\x85", "\xa0", "\u2028", "\u2029"):
            for command, expected in ((f"python3 >out{character} test_a.py", [["test_a.py"]]),
                                      (f"python3 >{character} test_a.py", [["test_a.py"]]),
                                      (f"python3 >out{character}test_a.py", []),
                                      (f"python3 >out {character}test_a.py", [])):
                with self.subTest(command=command):
                    self.assertEqual(list(check_test_registration.workflow_script_invocations(command)), expected)

    def test_workflow_continuations_preserve_shell_comment_boundaries(self):
        for command, expected in (("echo x\\\n# note; python3 test_a.py", [["test_a.py"]]),
                                  ("echo x\\\n # note; python3 test_a.py", []),
                                  ("echo \\\n# note; python3 test_a.py", []),
                                  ("# note\\\npython3 test_a.py", [["test_a.py"]]),
                                  ("echo x # note\\\npython3 test_a.py", [["test_a.py"]]),
                                  ("echo 'x\\\n# note; python3 test_a.py'", []),
                                  ('echo "x\\\n# note; python3 test_a.py"', []),
                                  ("echo x\\\r\n# note; python3 test_a.py", [])):
            with self.subTest(command=command):
                self.assertEqual(list(check_test_registration.workflow_script_invocations(command)), expected)

    def test_workflow_run_lines_joins_bash_line_continuations_within_a_step(self):
        content = (
            "jobs:\n  build:\n    steps:\n"
            "      - name: x\n        run: |\n          python3 \\\n            tools/test_one.py \\\n            Main\n"
            "          echo a\\\\\n"
            "      - name: y\n        run: |\n          python3 \\\n            tools/test_two.py\n"
            "          echo b\n"
        )
        lines = [line.strip() for line in check_test_registration.workflow_run_lines(content)]
        self.assertEqual(lines, [
            "python3 tools/test_one.py Main",
            "echo a\\\\",
            "python3 tools/test_two.py",
            "echo b",
        ])

    def test_workflow_run_lines_ignores_disabled_jobs_and_steps(self):
        content = (
            "jobs:\n  always_off:\n    steps:\n"
            "      - run: python3 tools/test_disabled_job.py\n"
            "    if: false\n"
            "  build:\n    steps:\n"
            "      - if: ${{ false }}\n        run: python3 tools/test_disabled_before.py\n"
            "      - run: >-\n          python3\n          tools/test_disabled_after.py\n"
            "        if: 'false' # disabled for now\n"
            "      - if: runner.os == 'Linux'\n        run: python3 tools/test_conditional.py\n"
            "      - run: python3 tools/test_unconditional.py\n"
            "  off_first:\n    if: ${{ false }}\n    steps:\n"
            "      - run: |\n          python3 tools/test_disabled_early_job.py\n"
        )
        lines = [line.strip() for line in check_test_registration.workflow_run_lines(content)]
        self.assertEqual(lines, ["python3 tools/test_conditional.py", "python3 tools/test_unconditional.py"])

    def test_workflow_run_lines_reads_entire_plain_condition(self):
        content = (
            "jobs:\n  build:\n    if: false\n"
            "      || github.event_name == 'push'\n"
            "    steps:\n"
            "      - if: false # first term\n"
            "          || github.event_name == 'push'\n"
            "        run: python3 tools/test_live.py\n"
            "      - if: false\n"
            "        run: python3 tools/test_disabled.py\n"
        )
        lines = list(check_test_registration.workflow_run_lines(content))
        self.assertEqual(lines, ["python3 tools/test_live.py"])

    def test_workflow_run_lines_handles_block_conditions(self):
        content = (
            "jobs:\n  off:\n    if: >- # job disabled\n      false\n"
            "    steps:\n      - run: python3 tools/test_disabled_job.py\n"
            "  build:\n    if: >-\n      false\n"
            "      || github.event_name == 'push'\n"
            "    steps:\n"
            "      - if: |2-\n          ${{\n          false\n          }}\n"
            "        run: python3 tools/test_disabled_step.py\n"
            "      - if: >-\n          false\n"
            "          || github.event_name == 'push'\n"
            "        run: python3 tools/test_live.py\n"
            "      - if: |-\n          false # block content, not a YAML comment\n"
            "        run: python3 tools/test_block_text.py\n"
        )
        lines = list(check_test_registration.workflow_run_lines(content))
        self.assertEqual(lines, ["python3 tools/test_live.py", "python3 tools/test_block_text.py"])

    def test_workflow_run_lines_excludes_comments_outside_condition_blocks(self):
        for header in (">-", ">4-", "|-4"):
            with self.subTest(header=header):
                content = (
                    "jobs:\n  build:\n    steps:\n"
                    f"      - if: {header}\n"
                    "            false\n"
                    "          # disabled temporarily\n"
                    "        run: python3 tools/test_disabled.py\n"
                    "      - run: python3 tools/test_live.py\n"
                )
                self.assertEqual(list(check_test_registration.workflow_run_lines(content)),
                                 ["python3 tools/test_live.py"])

    def test_workflow_run_lines_keeps_quotes_inside_condition_blocks(self):
        content = (
            "jobs:\n  build:\n    steps:\n"
            "      - if: >-\n          'false'\n"
            "        run: python3 tools/test_truthy.py\n"
            "      - if: 'false'\n"
            "        run: python3 tools/test_disabled.py\n"
        )
        self.assertEqual(list(check_test_registration.workflow_run_lines(content)), ["python3 tools/test_truthy.py"])
    def test_unittest_classes_reads_local_test_methods(self):
        suites = self._classes(
            "import unittest\n"
            "class Sample(unittest.TestCase):\n"
            "    def test_one(self):\n        pass\n"
            "    def helper(self):\n        pass\n"
            "class Helper:\n"
            "    def test_thing(self):\n        pass\n"
        )
        self.assertEqual(suites, {"Sample": {"test_one"}})

    def test_unittest_classes_collects_methods_from_a_local_base(self):
        suites = self._classes(
            "import unittest\n"
            "class Base(unittest.TestCase):\n"
            "    def test_shared(self):\n        pass\n"
            "class Derived(Base):\n"
            "    def test_own(self):\n        pass\n"
        )
        self.assertEqual(suites["Base"], {"test_shared"})
        self.assertEqual(suites["Derived"], {"test_shared", "test_own"})

    def test_unittest_classes_reports_an_imported_base_as_unresolved(self):
        suites = self._classes(
            "from helpers import SharedTestCase\n"
            "class Sample(SharedTestCase):\n"
            "    def test_one(self):\n        pass\n"
        )
        self.assertEqual(suites, {"Sample": None})

    def test_unittest_classes_accepts_only_known_class_decorators(self):
        self.assertEqual(self._classes(
            "import unittest\n"
            "def enrich(cls):\n    return cls\n"
            "@enrich\n"
            "class Sample(unittest.TestCase):\n"
            "    def test_one(self):\n        pass\n"
        ), {"Sample": None})
        self.assertEqual(self._classes(
            "import unittest\n"
            "@unittest.skip('later')\n"
            "class Sample(unittest.TestCase):\n"
            "    def test_one(self):\n        pass\n"
        ), {"Sample": {"test_one"}})

    def test_unittest_classes_resolves_metaclass_type_only_when_it_is_the_builtin(self):
        self.assertEqual(self._classes(
            "import unittest\n"
            "class Sample(unittest.TestCase, metaclass=type):\n"
            "    def test_one(self):\n        pass\n"
        ), {"Sample": {"test_one"}})
        self.assertEqual(self._classes(
            "import unittest\n"
            "def build():\n    return object\n"
            "type = build()\n"
            "class Sample(unittest.TestCase, metaclass=type):\n"
            "    def test_one(self):\n        pass\n"
        ), {"Sample": None})

    def test_unittest_classes_treats_a_base_init_subclass_as_unresolved(self):
        self.assertEqual(self._classes(
            "import unittest\n"
            "class Sample(unittest.TestCase):\n"
            "    def __init_subclass__(cls):\n        pass\n"
            "    def test_one(self):\n        pass\n"
        ), {"Sample": {"test_one"}})
        inherited = self._classes(
            "import unittest\n"
            "class Base(unittest.TestCase):\n"
            "    def __init_subclass__(cls):\n        pass\n"
            "    def test_shared(self):\n        pass\n"
            "class Derived(Base):\n"
            "    def test_own(self):\n        pass\n"
        )
        self.assertEqual(inherited["Base"], {"test_shared"})
        self.assertIsNone(inherited["Derived"])

    def test_unittest_classes_omits_a_class_without_test_methods(self):
        suites = self._classes(
            "import unittest\n"
            "class Sample(unittest.TestCase):\n"
            "    def helper(self):\n        pass\n"
        )
        self.assertEqual(suites, {})

    def test_unrun_scripts_match_a_whole_path_and_a_trailing_suffix_only(self):
        files = ["tools/tests/test_a.py", "tools/tests/helper.py", "core/libs/tests/GuestThing.cpp"]
        scripts, unrun = check_test_registration._unrun_scripts_from(files, ["test_a.py"])
        self.assertEqual(scripts, ["tools/tests/test_a.py"])
        self.assertEqual(unrun, [])
        self.assertEqual(check_test_registration._unrun_scripts_from(files, ["tools/tests/test_a.py"])[1], [])
        self.assertEqual(check_test_registration._unrun_scripts_from(files, [])[1], ["tools/tests/test_a.py"])
        self.assertEqual(check_test_registration._unrun_scripts_from(files, ["other/tests/test_a.py"])[1],
                         ["tools/tests/test_a.py"])
        boundary = ["tools/tests/test_a.py", "tools/mytests/test_a.py"]
        self.assertEqual(check_test_registration._unrun_scripts_from(boundary, ["tests/test_a.py"])[1],
                         ["tools/mytests/test_a.py"])

    def _classes(self, source):
        import tempfile
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "test_sample.py"
            path.write_text(source, encoding="utf-8")
            return check_test_registration.unittest_classes(path)


class ClosedPipeTests(unittest.TestCase):
    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        root = Path(__file__).resolve().parents[2]
        tool = root / "tools" / "check_test_registration.py"
        for options in (["--scripts"], ["--scripts", "--json"]):
            with self.subTest(options=options):
                read_fd, write_fd = os.pipe()
                os.close(read_fd)
                try:
                    result = subprocess.run([sys.executable, str(tool), *options], cwd=root,
                                            stdout=write_fd, stderr=subprocess.PIPE)
                finally:
                    os.close(write_fd)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stderr, b"")

    def test_write_stdout_ignores_absent_stdout(self):
        original = check_test_registration.sys.stdout
        try:
            check_test_registration.sys.stdout = None
            check_test_registration.write_stdout("output")
        finally:
            check_test_registration.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_null_device_open_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

        original = check_test_registration.sys.stdout
        try:
            broken = BrokenPipe()
            check_test_registration.sys.stdout = broken
            with patch.object(check_test_registration.os, "open", side_effect=OSError(24, "too many open files")):
                check_test_registration.write_stdout("output")
            self.assertIsNot(check_test_registration.sys.stdout, broken)
            check_test_registration.sys.stdout.flush()
        finally:
            check_test_registration.sys.stdout = original

    def test_write_stdout_discards_pending_output_when_the_redirect_fails(self):
        class BrokenPipe:
            def write(self, text):
                raise BrokenPipeError(32, "broken pipe")

            def fileno(self):
                return 1

        original = check_test_registration.sys.stdout
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            broken = BrokenPipe()
            check_test_registration.sys.stdout = broken
            with patch.object(check_test_registration.os, "open", return_value=devnull), \
                    patch.object(check_test_registration.os, "dup2", side_effect=OSError(22, "invalid argument")) as dup2:
                check_test_registration.write_stdout("output")
            dup2.assert_called_once_with(devnull, 1)
            self.assertIsNot(check_test_registration.sys.stdout, broken)
            check_test_registration.sys.stdout.flush()
        finally:
            check_test_registration.sys.stdout = original


if __name__ == "__main__":
    unittest.main()
