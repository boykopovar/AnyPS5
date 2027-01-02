import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPT = 'compare_configure_checks.py'
TOOLS = Path(__file__).resolve().parents[1]


class Tests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)

    def run_tool(self, *args):
        return subprocess.run([sys.executable, str(TOOLS / SCRIPT), *map(str, args)], capture_output=True,
                              encoding="utf-8", timeout=10, env={**os.environ, "PATH": "", "PYTHONIOENCODING": "ascii"})

    def test_added_removed_changed_and_read_only(self):
        a,b=self.root/"旧.txt",self.root/"新.txt"
        a.write_text("//Have include a\nA:INTERNAL=1\n//Test B\nB:INTERNAL=0\n//Test C\nC:INTERNAL=1\n",encoding="utf-8-sig")
        b.write_text("//Have include a\nA:INTERNAL=2\n//Test C changed\nC:INTERNAL=1\n//Test D\nD:INTERNAL=1\n",encoding="utf-8")
        before={p.name:(p.read_bytes(),p.stat().st_mtime_ns) for p in self.root.iterdir()}
        result=self.run_tool(a,b)
        self.assertEqual(result.returncode,1,result.stderr)
        data=json.loads(result.stdout)
        self.assertEqual(data["added"],[{"name":"D","value":"1","help":"Test D"}])
        self.assertEqual(data["removed"],[{"name":"B","value":"0","help":"Test B"}])
        self.assertEqual([c["name"] for c in data["changed"]],["A","C"])
        self.assertEqual(data["changed"][0]["after"]["value"],"2")
        self.assertEqual(before,{p.name:(p.read_bytes(),p.stat().st_mtime_ns) for p in self.root.iterdir()})
        self.assertEqual(self.run_tool(a,a).returncode,0)

    def test_ignores_build_settings_when_probes_match(self):
        before, after = self.root / "before.txt", self.root / "after.txt"
        probe = "//Have include stdint.h\nHAVE_STDINT_H:INTERNAL=1\n"
        before.write_text(probe + "CMAKE_C_COMPILER:FILEPATH=/opt/gcc\nBUILD_TESTING:BOOL=ON\n", encoding="utf-8")
        after.write_text(probe + "CMAKE_C_COMPILER:FILEPATH=/opt/clang\nBUILD_TESTING:BOOL=OFF\n", encoding="utf-8")
        result = self.run_tool(before, after)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(json.loads(result.stdout), {"added": [], "removed": [], "changed": []})

    def test_cache_record_boundaries(self):
        baseline, candidate = self.root / "baseline", self.root / "candidate"
        baseline.write_bytes(b" \t//Test PADDED\r\n// continuation\r\n PADDED:INTERNAL=1\r\n"
                             b"//Test OLD\r\nOLD:INTERNAL=1\r\n\tOLD:STRING=manual\r\n")
        candidate.write_bytes(b"")
        result = self.run_tool(baseline, candidate)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(json.loads(result.stdout)["removed"], [
            {"name": " PADDED", "value": "1", "help": "Test PADDED continuation"},
        ])

    def test_compare_flag_with_value(self):
        baseline, candidate = self.root / "baseline", self.root / "candidate"
        checks = "//Test FLAG\nFLAG:INTERNAL=1\n//Test FLAG=2\nFLAG=2:INTERNAL="
        probe = "//Result of TRY_COMPILE\nPROBE=2:INTERNAL="
        baseline.write_text(checks + "1\n" + probe + "TRUE\n", encoding="utf-8")
        candidate.write_text(checks + "\n" + probe + "FALSE\n", encoding="utf-8")
        result = self.run_tool(baseline, candidate)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(json.loads(result.stdout)["changed"], [{
            "name": "FLAG=2",
            "before": {"value": "1", "help": "Test FLAG=2"},
            "after": {"value": "", "help": "Test FLAG=2"},
        }, {
            "name": "PROBE=2",
            "before": {"value": "TRUE", "help": "Result of TRY_COMPILE"},
            "after": {"value": "FALSE", "help": "Result of TRY_COMPILE"},
        }])

    def test_compare_equals_names(self):
        baseline, candidate = self.root / "baseline", self.root / "candidate"
        prefix = "P" * 65
        for name, help_lines in (("=PROBE", "//Test =PROBE"), (f"{prefix} =2", f"//Test {prefix}\n// =2"),
                                 ('"A"=PROBE', '//Test "A"=PROBE'), ('FOO":bar=2', '//Test FOO":bar=2')):
            with self.subTest(name=name):
                key = f'"{name}"' if ":" in name else name
                entry = f"{help_lines}\n{key}:INTERNAL="
                baseline.write_text(entry + "TRUE\n", encoding="utf-8")
                candidate.write_text(entry + "FALSE\n", encoding="utf-8")
                result = self.run_tool(baseline, candidate)
                self.assertEqual(result.returncode, 1, result.stderr)
                self.assertEqual(json.loads(result.stdout)["changed"], [{
                    "name": name,
                    "before": {"value": "TRUE", "help": f"Test {name}"},
                    "after": {"value": "FALSE", "help": f"Test {name}"},
                }])

    def test_untyped_assignments_replace_checks(self):
        baseline, candidate = self.root / "baseline", self.root / "candidate"
        checks = '//Test A\nA:INTERNAL=1\n//Test B\n"B=C":INTERNAL=0\n//Test =C\n=C:INTERNAL=1\n'
        baseline.write_text(checks, encoding="utf-8")
        candidate.write_text(checks + '//Test A\nA=manual:INTERNAL=1\n"B=C"=manual\n=C=manual\n', encoding="utf-8")
        result = self.run_tool(baseline, candidate)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(json.loads(result.stdout), {
            "added": [], "changed": [], "removed": [
                {"name": "=C", "value": "1", "help": "Test =C"},
                {"name": "A", "value": "1", "help": "Test A"},
                {"name": "B=C", "value": "0", "help": "Test B"},
            ],
        })

    def test_empty_and_invalid_inputs(self):
        a,b=self.root/"a",self.root/"b"
        a.write_text("OPT:BOOL=ON\n",encoding="utf-8")
        b.write_bytes(b"")
        r=self.run_tool(a,b)
        self.assertEqual(r.returncode,0,r.stderr)
        self.assertEqual(json.loads(r.stdout),{"added":[],"removed":[],"changed":[]})
        b.write_bytes(b"\xff")
        r=self.run_tool(a,b)
        self.assertEqual(r.returncode,2)
        self.assertEqual(r.stdout,"")
        self.assertIn(str(b), r.stderr)
        self.assertIn(str(b), self.run_tool(b, a).stderr)

    def test_value_changes_after_unicode_separators_are_reported(self):
        baseline, candidate = self.root / "baseline", self.root / "candidate"
        for separator in ("\u0085", "\u2028", "\u2029"):
            with self.subTest(separator=separator):
                before, after = f"prefix{separator}before", f"prefix{separator}after"
                baseline.write_text(f"//Test FEATURE\nFEATURE:INTERNAL={before}\n", encoding="utf-8")
                candidate.write_text(f"//Test FEATURE\nFEATURE:INTERNAL={after}\n", encoding="utf-8")
                result = self.run_tool(baseline, candidate)
                self.assertEqual(result.returncode, 1, result.stderr)
                self.assertEqual(json.loads(result.stdout), {
                    "added": [], "removed": [], "changed": [{
                        "name": "FEATURE", "before": {"value": before, "help": "Test FEATURE"},
                        "after": {"value": after, "help": "Test FEATURE"},
                    }],
                })

    def test_value_padding_does_not_change_checks(self):
        baseline, candidate = self.root / "baseline", self.root / "candidate"
        baseline.write_bytes(b"//Test A\nA:INTERNAL=1\n//Test B\nB:INTERNAL='text '\n")
        candidate.write_bytes(b"//Test A\r\nA:INTERNAL=1 \t\r\n//Test B\r\nB:INTERNAL='text ' \t\r\n")
        result = self.run_tool(baseline, candidate)
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertEqual(json.loads(result.stdout), {"added": [], "removed": [], "changed": []})

    def test_embedded_carriage_returns_are_reported(self):
        baseline, candidate = self.root / "baseline", self.root / "candidate"
        baseline.write_bytes(b"//Test FEATURE\nFEATURE:INTERNAL=prefix\rold\n")
        candidate.write_bytes(b"//Test FEATURE\r\nFEATURE:INTERNAL=prefix\rnew\r\n")
        result = self.run_tool(baseline, candidate)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(json.loads(result.stdout)["changed"], [{
            "name": "FEATURE",
            "before": {"value": "prefix\rold", "help": "Test FEATURE"},
            "after": {"value": "prefix\rnew", "help": "Test FEATURE"},
        }])

    def test_missing_file_is_a_usage_error(self):
        a = self.root / "a"
        a.write_text("OPT:BOOL=ON\n", encoding="utf-8")
        for args in ((a, self.root / "missing"), (self.root / "missing", a)):
            with self.subTest(args=args):
                result = self.run_tool(*args)
                self.assertEqual(result.returncode, 2)
                self.assertEqual(result.stdout, "")
                self.assertTrue(result.stderr)

    def test_help_only_change_is_reported_with_same_value(self):
        a, b = self.root / "a", self.root / "b"
        a.write_text("//Test old help\nX:INTERNAL=1\n", encoding="utf-8")
        b.write_text("//Test new help\nX:INTERNAL=1\n", encoding="utf-8")
        result = self.run_tool(a, b)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(json.loads(result.stdout)["changed"], [{
            "name": "X", "before": {"value": "1", "help": "Test old help"},
            "after": {"value": "1", "help": "Test new help"},
        }])
        values_only = self.run_tool(a, b, "--values-only")
        self.assertEqual(values_only.returncode, 0, values_only.stderr)
        self.assertEqual(json.loads(values_only.stdout), {"added": [], "removed": [], "changed": []})

        b.write_text("//Test new help\nX:INTERNAL=2\n", encoding="utf-8")
        values_changed = self.run_tool(a, b, "--values-only")
        self.assertEqual(values_changed.returncode, 1, values_changed.stderr)
        self.assertEqual(json.loads(values_changed.stdout)["changed"], [{
            "name": "X", "before": {"value": "1", "help": "Test old help"},
            "after": {"value": "2", "help": "Test new help"},
        }])

    def test_multiline_probe_help_change(self):
        a, b = self.root / "a", self.root / "b"
        for path, detail in ((a, "old"), (b, "new")):
            path.write_text(f"//Test FEATURE\n//\\n{detail}\nFEATURE:INTERNAL=1\n", encoding="utf-8")
        result = self.run_tool(a, b)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(json.loads(result.stdout)["changed"], [{
            "name": "FEATURE", "before": {"value": "1", "help": "Test FEATURE\nold"},
            "after": {"value": "1", "help": "Test FEATURE\nnew"},
        }])

    def test_variable_probe_change_is_reported(self):
        baseline, candidate = self.root / "baseline", self.root / "candidate"
        for cache, value in ((baseline, "1"), (candidate, "")):
            cache.write_text(f"//Have variable timezone\nHAVE_TIMEZONE:INTERNAL={value}\n", encoding="utf-8")
        result = self.run_tool(baseline, candidate)
        self.assertEqual(result.returncode, 1, result.stderr)
        change, = json.loads(result.stdout)["changed"]
        self.assertEqual((change["name"], change["before"]["value"], change["after"]["value"]),
                         ("HAVE_TIMEZONE", "1", ""))

    def test_repeatable_probe_filters_apply_to_both_cache_sides(self):
        baseline, candidate = self.root / "baseline", self.root / "candidate"
        for cache, timezone, compile_result in ((baseline, "1", "TRUE"), (candidate, "0", "FALSE")):
            cache.write_text("//Have variable timezone\n"
                             f"HAVE_TIMEZONE:INTERNAL={timezone}\n"
                             "//Result of TRY_COMPILE\n"
                             f"COMPILE_RESULT:INTERNAL={compile_result}\n", encoding="utf-8")

        unfiltered = self.run_tool(baseline, candidate)
        self.assertEqual(unfiltered.returncode, 1, unfiltered.stderr)
        self.assertEqual([change["name"] for change in json.loads(unfiltered.stdout)["changed"]],
                         ["COMPILE_RESULT", "HAVE_TIMEZONE"])

        included = self.run_tool(baseline, candidate, "--include", "HAVE_*")
        self.assertEqual(included.returncode, 1, included.stderr)
        self.assertEqual([change["name"] for change in json.loads(included.stdout)["changed"]], ["HAVE_TIMEZONE"])

        repeated = self.run_tool(baseline, candidate, "--include", "HAVE_*", "--include", "COMPILE_*")
        self.assertEqual(repeated.returncode, 1, repeated.stderr)
        self.assertEqual([change["name"] for change in json.loads(repeated.stdout)["changed"]],
                         ["COMPILE_RESULT", "HAVE_TIMEZONE"])

        excluded = self.run_tool(baseline, candidate, "--include", "HAVE_*", "--exclude", "HAVE_TIMEZONE")
        self.assertEqual(excluded.returncode, 0, excluded.stderr)
        self.assertEqual(json.loads(excluded.stdout), {"added": [], "removed": [], "changed": []})

    def test_architecture_dependent_sizes_do_not_hide_compile_result_changes(self):
        baseline, candidate = self.root / "baseline", self.root / "candidate"
        for cache, value in ((baseline, "TRUE"), (candidate, "FALSE")):
            cache.write_text("//CHECK_TYPE_SIZE: sizeof(architecture_type)\nARCH_SIZE:INTERNAL=0\n"
                             f"//Result of TRY_COMPILE\nCOMPILE_RESULT:INTERNAL={value}\n", encoding="utf-8")
        result = self.run_tool(baseline, candidate)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(json.loads(result.stdout), {
            "added": [], "removed": [], "changed": [{
                "name": "COMPILE_RESULT", "before": {"value": "TRUE", "help": "Result of TRY_COMPILE"},
                "after": {"value": "FALSE", "help": "Result of TRY_COMPILE"},
            }],
        })
        self.assertEqual(self.run_tool(baseline, baseline).returncode, 0)

    def test_seed_omissions_can_be_added_or_removed(self):
        baseline, candidate = self.root / "baseline", self.root / "candidate"
        baseline.write_text("", encoding="utf-8")
        candidate.write_text("//CHECK_TYPE_SIZE: sizeof(architecture_type)\nARCH_SIZE:INTERNAL=0\n"
                             "//Result of TRY_COMPILE\nHAVE_ARCH_SIZE:INTERNAL=TRUE\n", encoding="utf-8")
        entries = [{"name": "ARCH_SIZE", "value": "0", "help": "CHECK_TYPE_SIZE: sizeof(architecture_type)"},
                   {"name": "HAVE_ARCH_SIZE", "value": "TRUE", "help": "Result of TRY_COMPILE"}]
        for before, after, kind in ((baseline, candidate, "added"), (candidate, baseline, "removed")):
            with self.subTest(kind=kind):
                result = self.run_tool(before, after)
                self.assertEqual(result.returncode, 1, result.stderr)
                expected = {"added": [], "removed": [], "changed": []}
                expected[kind] = entries
                self.assertEqual(json.loads(result.stdout), expected)

    def test_added_and_removed_are_sorted_by_name(self):
        a, b = self.root / "a", self.root / "b"
        a.write_text("//Test Z\nZ:INTERNAL=1\n//Test M\nM:INTERNAL=1\n//Test A\nA:INTERNAL=1\n", encoding="utf-8")
        b.write_text("//Test Y\nY:INTERNAL=1\n//Test B\nB:INTERNAL=1\n", encoding="utf-8")
        data = json.loads(self.run_tool(a, b).stdout)
        self.assertEqual([c["name"] for c in data["added"]], ["B", "Y"])
        self.assertEqual([c["name"] for c in data["removed"]], ["A", "M", "Z"])


    def test_closed_output_pipe_keeps_the_exit_status_without_a_traceback(self):
        a, b = self.root / "a", self.root / "b"
        a.write_text("//Test A\nA:INTERNAL=1\n", encoding="utf-8")
        b.write_text("//Test A\nA:INTERNAL=2\n", encoding="utf-8")
        for before, after, code in ((a, b, 1), (a, a, 0)):
            with self.subTest(code=code):
                read_fd, write_fd = os.pipe()
                os.close(read_fd)
                try:
                    result = subprocess.run([sys.executable, str(TOOLS / SCRIPT), str(before), str(after)],
                                            stdout=write_fd, stderr=subprocess.PIPE)
                finally:
                    os.close(write_fd)
                self.assertEqual(result.returncode, code, result.stderr)
                self.assertEqual(result.stderr, b"")

    def test_prototype_definition_result_changes_are_compared(self):
        baseline, candidate = self.root / "baseline", self.root / "candidate"
        for cache, value, control in ((baseline, "1", "before"), (candidate, "0", "after")):
            cache.write_text("//Have correct prototype for puts\n"
                             f"PUTS_PROTOTYPE:INTERNAL={value}\n"
                             f"//Control\nSTRING_CONTROL:STRING={control}\n", encoding="utf-8")
        result = self.run_tool(baseline, candidate)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(json.loads(result.stdout), {
            "added": [], "removed": [], "changed": [{
                "name": "PUTS_PROTOTYPE",
                "before": {"value": "1", "help": "Have correct prototype for puts"},
                "after": {"value": "0", "help": "Have correct prototype for puts"},
            }],
        })

    def test_nul_cache_input_is_rejected_in_either_operand(self):
        baseline, candidate = self.root / "baseline", self.root / "candidate"
        valid = b"//Test FIRST\nFIRST:INTERNAL=1\n"
        invalid = valid + b"//Test SECOND\nSECOND:INTERNAL=a\0b\n"
        for path in (baseline, candidate):
            with self.subTest(path=path):
                baseline.write_bytes(valid)
                candidate.write_bytes(valid)
                path.write_bytes(invalid)
                result = self.run_tool(baseline, candidate)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertEqual(result.stdout, "")
                self.assertIn(f"{path}:4", result.stderr)
                self.assertIn("NUL byte", result.stderr)
                self.assertNotIn("Traceback", result.stderr)


if __name__ == "__main__":
    unittest.main()
