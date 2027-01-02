import sys
import tempfile
import unittest
from pathlib import Path

import library_oracle

BINARY, MODULES = (Path(argument) for argument in sys.argv[1:3])
OVERFLOW = "strtol\ts:99999999999999999999,outptr:0,i:10\tr64\tok\t0x7fffffffffffffff\t-\ta1=ptr+20"
OPEN = "open\ts:/oracle_nonexistent/file,i:0,i:0\tret\tok\t0xffffffff\t-"


class ReplayExecutableTests(unittest.TestCase):
    def replay(self, *rows):
        with tempfile.TemporaryDirectory() as directory:
            golden = Path(directory) / "rows.golden.tsv"
            golden.write_text("".join(f"{row}\n" for row in rows), encoding="utf-8")
            return library_oracle.replay(BINARY, MODULES, golden, set(), 30)

    def test_the_errno_of_a_call_is_compared(self):
        self.assertEqual(self.replay(f"a\tlibc.sprx\t{OVERFLOW}\terrno=34", f"b\tlibkernel.sprx\t{OPEN}\terrno=2"),
                         ({}, "compared 2 mismatched 0 skipped 0"))
        findings, summary = self.replay(f"a\tlibc.sprx\t{OVERFLOW}\terrno=22", f"b\tlibkernel.sprx\t{OPEN}\terrno=0")
        self.assertEqual(summary, "compared 2 mismatched 2 skipped 0")
        self.assertEqual({case: library_oracle.different_values(detail) for case, (_, detail) in findings.items()}, {"a": "errno=34", "b": "errno=2"})

    def test_errno_is_cleared_before_the_call(self):
        zero = "strtol\ts:7,null,i:10\tr64\tok\t0x7\t-\terrno=0"
        self.assertEqual(self.replay(f"a\tlibc.sprx\t{OVERFLOW}\terrno=34", f"b\tlibc.sprx\t{zero}"), ({}, "compared 2 mismatched 0 skipped 0"))

    def test_a_row_without_errno_ignores_it(self):
        self.assertEqual(self.replay(f"a\tlibc.sprx\t{OVERFLOW}"), ({}, "compared 1 mismatched 0 skipped 0"))

    def test_an_unreadable_errno_is_refused(self):
        for field in ("errno=", "errno=-1", "errno=0x16", "errno=EINVAL", "errno=22\terrno=22"):
            with self.subTest(field=field):
                findings, summary = self.replay(f"a\tlibc.sprx\t{OVERFLOW}\t{field}")
                self.assertEqual((findings["a"][0], summary), ("badspec", "compared 0 mismatched 0 skipped 1"))

    def test_an_unreadable_number_is_refused(self):
        for spec in ("s:7,null,i:bad", "s:7,null,i:99999999999999999999", "out:bad,null,i:10", "s:7,null,i:10,i:0,i:0,i:0,i:bad"):
            with self.subTest(spec=spec):
                findings, summary = self.replay(f"a\tlibc.sprx\t{OVERFLOW}", f"b\tlibc.sprx\tstrtol\t{spec}\tr64\tok\t0x7\t-", f"c\tlibc.sprx\t{OVERFLOW}")
                self.assertEqual({case: kind for case, (kind, _) in findings.items()}, {"b": "badspec"})
                self.assertEqual(summary, "compared 2 mismatched 0 skipped 1")

    def test_a_setup_call_runs_without_a_comparison(self):
        copy = "strcpy\tout:4,s:42\tsetup\tok\t0x0\t-"
        read = "atoi\tref:copy.0\tret\tok\t0x2a\t-"
        self.assertEqual(self.replay(f"copy\tlibc.sprx\t{copy}", f"read\tlibc.sprx\t{read}"), ({}, "compared 1 mismatched 0 skipped 1"))

    def test_a_setup_row_with_an_errno_is_refused(self):
        findings, summary = self.replay(f"a\tlibc.sprx\t{OVERFLOW.replace('r64', 'setup')}\terrno=34")
        self.assertEqual((findings.get("a", ("none",))[0], summary), ("badspec", "compared 0 mismatched 0 skipped 1"))

    def test_a_setup_call_that_cannot_run_is_reported(self):
        findings, _ = self.replay("a\tlibc.sprx\toracle_no_such_function\ti:0\tsetup\tok\t0x0\t-", "b\tlibc.sprx\tatoi\tref:gone.0\tsetup\tok\t0x0\t-")
        self.assertEqual({case: kind for case, (kind, _) in findings.items()}, {"a": "missing", "b": "badspec"})


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1])
