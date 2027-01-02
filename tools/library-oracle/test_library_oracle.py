import hashlib
import io
import re
import subprocess
import sys
import tempfile
import threading
import unittest
from unittest import mock
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_libc
import library_oracle


class Done:
    def __init__(self, returncode, stdout, stderr):
        self.returncode, self.stdout, self.stderr = returncode, stdout.encode(), stderr.encode()


class Script:
    def __init__(self, *outcomes):
        self.outcomes = list(outcomes)
        self.commands = []

    def __call__(self, command, **_):
        self.commands.append(command)
        outcome = self.outcomes.pop(0)
        if isinstance(outcome, BaseException):
            raise outcome
        return outcome


class ReplayTests(unittest.TestCase):
    def test_a_difference_disappearing_on_a_retry_fails_as_unstable(self):
        run = Script(Done(3, "DIFF\ta\tf(i:1) ret console=0x1 anyps5=0x0\n", "RUN\ta\nRUN\tb\n"),
                     Done(0, "SUMMARY\tcompared 1\tmismatched 0\tskipped 1\n", "RUN\ta\n"))
        with self.assertRaisesRegex(SystemExit, r"unstable result for a: interrupted attempt had diff: .*final rerun had no finding"):
            library_oracle.replay("replay", "modules", "x.golden.tsv", set(), 5, run)

    def test_a_changed_difference_on_a_retry_fails_as_unstable(self):
        run = Script(Done(3, "DIFF\ta\tfirst result\n", "RUN\ta\nRUN\tb\n"),
                     Done(0, "DIFF\ta\tsecond result\nSUMMARY\tcompared 1\tmismatched 1\tskipped 1\n", "RUN\ta\n"))
        with self.assertRaisesRegex(SystemExit, r"unstable result for a: interrupted attempt had diff: first result; final rerun had diff: second result"):
            library_oracle.replay("replay", "modules", "x.golden.tsv", set(), 5, run)

    def test_an_unterminated_interrupted_difference_is_ignored(self):
        run = Script(Done(3, "DIFF\ta\tpartial result", "RUN\ta\nRUN\tb\n"),
                     Done(0, "SUMMARY\tcompared 1\tmismatched 0\tskipped 1\n", "RUN\ta\n"))
        findings, _ = library_oracle.replay("replay", "modules", "x.golden.tsv", set(), 5, run)
        self.assertEqual(findings, {"b": ("crash", "exit code 3")})

    def test_a_crash_is_recorded_and_the_case_skipped_on_the_next_run(self):
        run = Script(Done(3, "DIFF\ta\tf(i:1) ret console=0x1 anyps5=0x0\n", "RUN\ta\nRUN\tb\n"),
                     Done(0, "DIFF\ta\tf(i:1) ret console=0x1 anyps5=0x0\nSUMMARY\tcompared 1\tmismatched 1\tskipped 1\n", "RUN\ta\n"))
        findings, summary = library_oracle.replay("replay", "modules", "x.golden.tsv", {"s"}, 5, run)
        self.assertEqual(findings, {"a": ("diff", "f(i:1) ret console=0x1 anyps5=0x0"), "b": ("crash", "exit code 3")})
        self.assertEqual(summary, "compared 1 mismatched 1 skipped 1")
        self.assertEqual(run.commands[0][2:4], ["--skip", "s"])
        self.assertEqual(run.commands[1][2:4], ["--skip", "b,s"])

    def test_a_hang_is_recorded_from_the_last_started_case(self):
        run = Script(subprocess.TimeoutExpired("replay", 5, output=b"", stderr=b"RUN\tc\n"),
                     Done(0, "MISSING\td\tsceMissing\nSUMMARY\tcompared 0\tmismatched 0\tskipped 2\n", ""))
        findings, _ = library_oracle.replay("replay", "modules", "x.golden.tsv", set(), 5, run)
        self.assertEqual(findings, {"c": ("hang", "timed out after 5 s"), "d": ("missing", "sceMissing")})

    def test_the_timeout_must_be_a_positive_finite_number(self):
        from contextlib import redirect_stderr
        from unittest.mock import patch
        for value in ("0", "-5", "nan", "inf", "x"):
            with self.subTest(value=value):
                errors = io.StringIO()
                with patch.object(library_oracle, "fetch") as fetch, redirect_stderr(errors), self.assertRaises(SystemExit) as raised:
                    library_oracle.main(["rtc", "--replay", "replay", "--timeout", value])
                self.assertEqual(raised.exception.code, 2)
                self.assertIn("--timeout: must be a positive number of seconds", errors.getvalue())
                fetch.assert_not_called()

    def test_the_timeout_ceiling_is_checked_before_fetch(self):
        from contextlib import redirect_stderr
        self.assertEqual(library_oracle.positive_seconds("0.25"), 0.25)
        for value in (str(threading.TIMEOUT_MAX + 1), "1e100"):
            with self.subTest(value=value):
                errors = io.StringIO()
                with mock.patch.object(library_oracle, "fetch") as fetch, redirect_stderr(errors), self.assertRaises(SystemExit) as raised:
                    library_oracle.main(["rtc", "--replay", "replay", "--timeout", value])
                self.assertEqual(raised.exception.code, 2)
                self.assertIn("--timeout: must be no greater than", errors.getvalue())
                self.assertNotIn("Traceback", errors.getvalue())
                fetch.assert_not_called()

    def test_a_subprocess_timeout_overflow_has_a_concise_diagnostic(self):
        with self.assertRaises(SystemExit) as raised:
            library_oracle.replay("replay", "modules", "x.golden.tsv", set(), 5, Script(OverflowError()))
        self.assertEqual(str(raised.exception), "x.golden.tsv: timeout 5 s cannot be represented by subprocess on this platform")

    def test_an_escaping_exception_is_recorded_with_its_message(self):
        run = Script(Done(3, "", "RUN\te\nterminate called after throwing an instance of 'std::runtime_error'\n  what():  bad packet\n"),
                     Done(0, "SUMMARY\tcompared 0\tmismatched 0\tskipped 1\n", ""))
        findings, _ = library_oracle.replay("replay", "modules", "x.golden.tsv", set(), 5, run)
        self.assertEqual(findings, {"e": ("throw", "bad packet")})

    def test_exception_details_before_the_last_started_case_do_not_leak(self):
        run = Script(Done(3, "", "RUN\tfirst\nwhat(): earlier case failed\nRUN\tsecond\n"),
                     Done(0, "SUMMARY\tcompared 0\tmismatched 0\tskipped 1\n", ""))
        findings, _ = library_oracle.replay("replay", "modules", "x.golden.tsv", set(), 5, run)
        self.assertEqual(findings, {"second": ("crash", "exit code 3")})

    def test_exception_details_after_the_last_started_case_are_attributed(self):
        run = Script(Done(3, "", "RUN\tfirst\nRUN\tsecond\nwhat(): second case failed\n"),
                     Done(0, "SUMMARY\tcompared 0\tmismatched 0\tskipped 1\n", ""))
        findings, _ = library_oracle.replay("replay", "modules", "x.golden.tsv", set(), 5, run)
        self.assertEqual(findings, {"second": ("throw", "second case failed")})

    def test_timeout_remains_dominant_over_exception_details(self):
        run = Script(subprocess.TimeoutExpired("replay", 5, output=b"", stderr=b"RUN\tsecond\nwhat(): still running\n"),
                     Done(0, "SUMMARY\tcompared 0\tmismatched 0\tskipped 1\n", ""))
        findings, _ = library_oracle.replay("replay", "modules", "x.golden.tsv", set(), 5, run)
        self.assertEqual(findings, {"second": ("hang", "timed out after 5 s")})

    def test_a_caught_exception_is_recorded_as_a_throw(self):
        run = Script(Done(0, "DIFF\tg\tsceAgcCbBranch(dcb:1024) threw 'reserved bits are set'\nSUMMARY\tcompared 1\tmismatched 1\tskipped 0\n", "RUN\tg\n"))
        findings, _ = library_oracle.replay("replay", "modules", "x.golden.tsv", set(), 5, run)
        self.assertEqual(findings, {"g": ("throw", "sceAgcCbBranch(dcb:1024) threw 'reserved bits are set'")})

    def test_a_failure_before_any_case_stops(self):
        run = Script(Done(139, "", "loader error\n"))
        with self.assertRaises(SystemExit):
            library_oracle.replay("replay", "modules", "x.golden.tsv", set(), 5, run)

    def test_a_missing_replay_executable_stops_before_fetching(self):
        from unittest.mock import patch
        with tempfile.TemporaryDirectory() as directory:
            missing = Path(directory) / "library_oracle_replay"
            with patch.object(library_oracle, "fetch") as fetch, \
                    self.assertRaisesRegex(SystemExit, f"no library_oracle_replay at {re.escape(str(missing))}; build it with: cmake --build "):
                library_oracle.main(["rtc", "--build", directory, "--replay", str(missing)])
            fetch.assert_not_called()


class ReplayDiscoveryTests(unittest.TestCase):
    def test_prefers_the_host_native_name(self):
        with tempfile.TemporaryDirectory() as directory:
            build = Path(directory)
            native = build / "Release" / "library_oracle_replay"
            foreign = build / "Debug" / "library_oracle_replay.exe"
            native.parent.mkdir()
            foreign.parent.mkdir()
            native.write_bytes(b"native")
            foreign.write_bytes(b"foreign")
            for platform, expected in (("win32", foreign), ("linux", native)):
                with self.subTest(platform=platform), mock.patch.object(library_oracle.sys, "platform", platform):
                    self.assertEqual(library_oracle.default_replay(build), expected)

    def test_accepts_one_cross_build_candidate(self):
        with tempfile.TemporaryDirectory() as directory, mock.patch.object(library_oracle.sys, "platform", "linux"):
            candidate = Path(directory) / "library_oracle_replay.exe"
            candidate.write_bytes(b"cross-build")
            self.assertEqual(library_oracle.default_replay(Path(directory)), candidate)

    def test_lists_ambiguous_candidates_and_requests_an_explicit_path(self):
        with tempfile.TemporaryDirectory() as directory:
            build = Path(directory)
            candidates = [build / name / "library_oracle_replay" for name in ("Debug", "Release")]
            for candidate in candidates:
                candidate.parent.mkdir()
                candidate.write_bytes(b"runner")
            with mock.patch.object(library_oracle.sys, "platform", "linux"), self.assertRaises(SystemExit) as raised:
                library_oracle.default_replay(build)
            self.assertIn("multiple library_oracle_replay candidates", str(raised.exception))
            self.assertIn("Debug", str(raised.exception))
            self.assertIn("Release", str(raised.exception))
            self.assertIn("pass --replay", str(raised.exception))

    def test_explicit_replay_path_overrides_discovery(self):
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / "chosen-replay"
            golden = Path(directory) / "rtc.golden.tsv"
            binary.write_bytes(b"runner")
            golden.write_text("case\tmeasurement\n", encoding="utf-8")
            with mock.patch.object(library_oracle, "default_replay") as discover, \
                    mock.patch.object(library_oracle, "fetch", return_value=golden), \
                    mock.patch.object(library_oracle, "replay", return_value=({}, "compared 1")) as replay, \
                    mock.patch.object(library_oracle, "case_ids", return_value={"case"}), \
                    mock.patch.object(library_oracle, "missing_warning", return_value=None):
                self.assertEqual(library_oracle.main(["rtc", "--build", directory, "--replay", str(binary)]), 0)
            discover.assert_not_called()
            self.assertEqual(replay.call_args.args[0], binary)


class LibcComparisonTests(unittest.TestCase):
    summary = "SUMMARY\tcompared 1\tmismatched 0\tskipped 0\n"
    row = "libc_a\tlibSceLibcInternal.sprx\tstrlen\ts:\tr64\tok\t0\t-\n"

    def compare(self, run, rows=None, pin=None):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            binary, golden = root / "replay", root / "libc.golden.tsv"
            binary.write_bytes(b"runner")
            (root / "libc.prx").write_bytes(b"module")
            golden.write_bytes((rows or self.row).encode())
            with mock.patch.dict(library_oracle.FAMILIES, libc=pin or check_libc.digest(golden)):
                return check_libc.compare(binary, root, golden, run)

    def missing(self):
        return Done(0, "MISSING\tlibc_a\tstrlen\nSUMMARY\tcompared 0\tmismatched 0\tskipped 1\n", "")

    def test_one_terminal_comparison_per_row(self):
        rows = self.row + self.row.replace("libc_a", "libc_ab")
        inputs = []

        def replay(command, **kwargs):
            inputs.append(Path(command[-1]).read_bytes())
            module = Path(command[1]) / "libc.prx"
            if len(inputs) == 1:
                self.assertFalse(module.exists())
                return Done(0, "MISSING\tlibc_a\tstrlen\nMISSING\tlibc_ab\tstrlen\nSUMMARY\tcompared 0\tmismatched 0\tskipped 2\n", "")
            self.assertEqual(module.read_bytes(), b"module")
            return Done(0, self.summary, "RUN\tlibc_a\n" if len(inputs) == 2 else "RUN\tlibc_ab\n")

        result = self.compare(replay, rows)
        self.assertEqual(inputs, [rows.encode(), *rows.encode().splitlines(keepends=True)])
        self.assertEqual(result["cases"], [dict(id=key, outcome="passed", exit=0) for key in ("libc_a", "libc_ab")])
        self.assertEqual(result["module"], hashlib.sha256(b"module").hexdigest())
        self.assertEqual(result["replay"], hashlib.sha256(b"runner").hexdigest())

    def test_no_retry_or_pass_on_incomplete_or_failed_comparison(self):
        start = "RUN\tlibc_a\n"
        for bad in [Done(0, self.summary, ""), Done(0, self.summary, start * 2), Done(0, self.summary, "RUN\tlibc_ab\n"),
                    Done(0, "", start), Done(0, self.summary * 2, start), Done(3, self.summary, start),
                    Done(0, "DIFF\tlibc_a\twrong\n" + self.summary, start), self.missing(),
                    Done(0, "SUMMARY\tcompared 1\tmismatched 1\tskipped 0\n", start), subprocess.TimeoutExpired("replay", 30)]:
            with self.subTest(bad=bad):
                run = Script(self.missing(), bad)
                case, = self.compare(run)["cases"]
                self.assertNotEqual(case["outcome"], "passed")
                self.assertEqual(len(run.commands), 2)
                if isinstance(bad, Done):
                    self.assertEqual(case["stdout"], bad.stdout.decode().splitlines())
                    self.assertEqual(case["stderr"], bad.stderr.decode().splitlines())

    def test_timeout_preserves_partial_output_and_marks_remaining_cases_not_run(self):
        rows = self.row + self.row.replace("libc_a", "libc_b") + self.row.replace("libc_a", "libc_c")
        missing = Done(0, "MISSING\tlibc_a\tstrlen\nMISSING\tlibc_b\tstrlen\nMISSING\tlibc_c\tstrlen\n"
                       "SUMMARY\tcompared 0\tmismatched 0\tskipped 3\n", "")
        timeout = subprocess.TimeoutExpired("replay", 30, output=b"RUN\tlibc_b\npartial stdout\n",
                                            stderr=b"RUN\tlibc_b\npartial stderr\n")
        run = Script(missing, Done(0, self.summary, "RUN\tlibc_a\n"), timeout)
        result = self.compare(run, rows)
        self.assertEqual(len(run.commands), 3)
        self.assertEqual(result["cases"], [
            dict(id="libc_a", outcome="passed", exit=0),
            dict(id="libc_b", outcome="timeout", exit=None,
                 stdout=["RUN\tlibc_b", "partial stdout"], stderr=["RUN\tlibc_b", "partial stderr"]),
            dict(id="libc_c", outcome="not_run", exit=None),
        ])

    def test_cli_prints_timeout_records_and_returns_nonzero(self):
        import json
        from contextlib import redirect_stderr, redirect_stdout

        result = dict(fixture="a" * 64, module="b" * 64, replay="c" * 64, cases=[
            dict(id="libc_a", outcome="passed", exit=0),
            dict(id="libc_b", outcome="timeout", exit=None, stdout=["partial"], stderr=[]),
            dict(id="libc_c", outcome="not_run", exit=None),
        ])
        with tempfile.TemporaryDirectory() as directory:
            build = Path(directory)
            binary = build / "tools/library-oracle" / ("library_oracle_replay.exe" if check_libc.os.name == "nt"
                                                            else "library_oracle_replay")
            module = build / "core/libs/libs/unpatched/libc.prx"
            binary.parent.mkdir(parents=True)
            module.parent.mkdir(parents=True)
            binary.write_bytes(b"runner")
            module.write_bytes(b"module")
            output, errors = io.StringIO(), io.StringIO()
            with mock.patch.object(sys, "argv", ["check_libc.py", "--build", directory]), \
                    mock.patch.object(check_libc.oracle, "fetch", return_value=Path("fixture.tsv")), \
                    mock.patch.object(check_libc, "compare", return_value=result), \
                    redirect_stdout(output), redirect_stderr(errors):
                status = check_libc.main()
        self.assertEqual(status, 1)
        self.assertEqual(errors.getvalue(), "")
        self.assertEqual(json.loads(output.getvalue()), result)

    def test_a_changed_module_cannot_pass(self):
        def replay(command, **kwargs):
            module = Path(command[1]) / "libc.prx"
            if not module.exists():
                return self.missing()
            module.write_bytes(b"different")
            return Done(0, self.summary, "RUN\tlibc_a\n")

        with self.assertRaises(SystemExit):
            self.compare(replay)

    def test_rejects_wrong_pin_duplicate_ids_and_fallback_resolution(self):
        with self.assertRaises(SystemExit):
            self.compare(Script(), pin="0" * 64)
        with self.assertRaises(SystemExit):
            self.compare(Script(), self.row * 2)
        with self.assertRaises(SystemExit):
            self.compare(Script(Done(0, self.summary, "RUN\tlibc_a\n")))


class KnownTests(unittest.TestCase):
    def test_classify_separates_new_known_and_now_matching_findings(self):
        known = {"a": ("diff", "#1", "ret=0x1"), "b": ("crash", "#2", ""), "c": ("diff", "#3", "ret=0x3"), "e": ("crash", "#4", ""), "s": ("skip", "env", "")}
        findings = {"a": ("diff", "f() ret console=0x0 anyps5=0x1"), "b": ("diff", "y"), "d": ("hang", "z"), "e": ("hang", "w")}
        new, expected, stale = library_oracle.classify(known, findings, {"a", "b", "c", "d", "e"})
        self.assertEqual([case for case, *_ in new], ["b", "d"])
        self.assertEqual([case for case, *_ in expected], ["a", "e"])
        self.assertEqual(stale, [("c", "diff", "#3")])

    def test_a_known_difference_covers_only_its_own_values(self):
        size = "scePthreadAttrGetstacksize(ref:kx_attr_init.0,out:8)"
        cases = (("a1=0000100000000000", " a1 console=0000010000000000 anyps5=0000100000000000", True),
                 ("a1=0000100000000000", " a1 console=0000010000000000 anyps5=0000200000000000", False),
                 ("a1=0000100000000000", " ret console=0x0 anyps5=0x16 a1 console=0000010000000000 anyps5=0000100000000000", False),
                 ("a1=0000100000000000", " ret console=0x0 anyps5=0x16", False),
                 ("retn=ptr+8 a1=00", " retn console=null anyps5=ptr+8 a1 console=01 anyps5=00", True),
                 ("retn=ptr+8 a1=00", " retn console=null anyps5=ptrrr8 a1 console=01 anyps5=00", False),
                 ("ret=*", " ret console=0x693020 anyps5=0x7f00", True),
                 ("ret=*", " ret console=0x693020 anyps5=0x7f00 a0 console=01 anyps5=00", False),
                 ("ret=*", " a0 console=01 anyps5=00", False),
                 ("errno=0", " errno console=22 anyps5=0", True),
                 ("errno=0", " errno console=22 anyps5=2", False),
                 ("ret=*", " ret console=0x693020 anyps5=0x7f00 errno console=22 anyps5=0", False),
                 ("", " ret console=0x0 anyps5=0x16", False))
        for values, difference, accepted in cases:
            with self.subTest(values=values, difference=difference):
                new, expected, _ = library_oracle.classify({"a": ("diff", "why", values)}, {"a": ("diff", size + difference)}, {"a"})
                self.assertEqual((len(new), len(expected)), (0, 1) if accepted else (1, 0))

    def test_write_known_records_the_values_and_keeps_a_wildcard_that_still_fits(self):
        findings = {"a": ("diff", "f(i:1) ret console=0x0 anyps5=0x1 a1 console=01 anyps5=00"), "b": ("diff", "g() ret console=0x5 anyps5=0x6"),
                    "c": ("diff", "h() a0 console=01 anyps5=02")}
        known = {"b": ("diff", "void", "ret=*"), "c": ("diff", "void", "ret=*")}
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "known.tsv"
            library_oracle.write_known(path, known, findings, set(findings))
            self.assertEqual(path.read_text(encoding="utf-8"), "a\tdiff\t\tret=0x1 a1=00\nb\tdiff\tvoid\tret=*\nc\tdiff\tvoid\ta0=02\n")
            self.assertEqual(library_oracle.classify(library_oracle.load_known(path), findings, set(findings))[0], [])

    def test_write_known_keeps_reasons_and_skips(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "known.tsv"
            path.write_text("# header\na\tdiff\t#1\ns\tskip\tenvironment\nold\tdiff\tgone\n", encoding="utf-8")
            known = library_oracle.load_known(path)
            library_oracle.write_known(path, known, {"a": ("diff", "x"), "n": ("crash", "y")}, {"a", "n", "old"})
            self.assertEqual(path.read_text(encoding="utf-8"), "a\tdiff\t#1\nn\tcrash\ns\tskip\tenvironment\n")

    def test_a_byte_order_mark_is_not_part_of_the_first_case(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "known.tsv"
            path.write_text("a\tdiff\t#1\tret=0x1\nb\tcrash\t#2\n", encoding="utf-8-sig")
            known = library_oracle.load_known(path)
            self.assertEqual(known, {"a": ("diff", "#1", "ret=0x1"), "b": ("crash", "#2", "")})
            new, expected, stale = library_oracle.classify(known, {"a": ("diff", "f() ret console=0x0 anyps5=0x1")}, {"a"})
            self.assertEqual((new, [case for case, *_ in expected]), ([], ["a"]))

    def test_an_unknown_kind_is_refused(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "known.tsv"
            path.write_text("a\tbroken\treason\n", encoding="utf-8")
            with self.assertRaises(SystemExit):
                library_oracle.load_known(path)

    def test_write_known_after_one_family_preserves_unrun_findings(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "known.tsv"
            path.write_text("libc-pass\tdiff\tnow matches\nlibc-change\tdiff\tkeep reason\nkernel-case\tcrash\tunrun reason\nskipped-case\tskip\tenvironment\n",
                            encoding="utf-8")
            replay_binary = Path(directory) / "library_oracle_replay"
            replay_binary.write_bytes(b"")
            golden = Path(directory) / "libc.golden.tsv"
            golden.write_text("libc-pass\tcase\nlibc-change\tcase\nlibc-new\tcase\nskipped-case\tcase\n", encoding="utf-8")
            findings = {"libc-change": ("throw", "new detail"), "libc-new": ("diff", "new finding")}
            with mock.patch.object(library_oracle, "fetch", return_value=golden) as fetch, \
                 mock.patch.object(library_oracle, "replay", return_value=(findings, "compared 3")) as replay, \
                 mock.patch("sys.stdout", new_callable=io.StringIO):
                result = library_oracle.main(["libc", "--known", str(path), "--replay", str(replay_binary), "--write-known"])
            self.assertEqual(result, 0)
            self.assertEqual(fetch.call_args.args[0], "libc")
            self.assertEqual(replay.call_args.args[3], {"skipped-case"})
            self.assertEqual(library_oracle.load_known(path), {
                "kernel-case": ("crash", "unrun reason", ""),
                "libc-change": ("throw", "keep reason", ""),
                "libc-new": ("diff", "", ""),
                "skipped-case": ("skip", "environment", ""),
            })

    def test_write_known_without_replayed_cases_preserves_existing_findings(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "known.tsv"
            known = {"unrun": ("diff", "reason", "ret=0x1"), "skip": ("skip", "environment", "")}
            library_oracle.write_known(path, known, {}, set())
            self.assertEqual(library_oracle.load_known(path), known)

    def test_the_committed_known_file_parses(self):
        known = library_oracle.load_known(library_oracle.HERE / "known.tsv")
        self.assertTrue(known)
        self.assertTrue(all(reason for _, reason, _ in known.values()))
        self.assertEqual([case for case, (kind, _, values) in known.items() if (kind == "diff") != bool(values)], [])


class FetchTests(unittest.TestCase):
    def test_a_local_family_is_read_from_the_repository_without_a_download(self):
        opener = mock.Mock()
        for family, path in library_oracle.LOCAL.items():
            self.assertNotIn(family, library_oracle.FAMILIES)
            self.assertEqual(library_oracle.fetch(family, Path("no-cache"), opener), path)
            ids = library_oracle.case_ids(path)
            self.assertTrue(ids)
            self.assertTrue(all(case.startswith(f"{family}_") for case in ids))
        opener.assert_not_called()

    def test_every_local_call_fits_the_replay(self):
        for path in library_oracle.LOCAL.values():
            rows = [line.split("\t") for line in path.read_text(encoding="utf-8").splitlines() if not line.startswith("#")]
            self.assertEqual(len(rows), len({row[0] for row in rows}))
            self.assertTrue(all(len(row) >= 8 and len(row[3].split(",")) <= 16 for row in rows))
        rows = [line.split("\t") for line in library_oracle.LOCAL["agcargs"].read_text(encoding="utf-8").splitlines() if not line.startswith("#")]
        self.assertTrue(all(len(row[3].split(",")) > 6 for row in rows))

    def test_cache_only_uses_a_validated_cache_without_calling_the_opener(self):
        data = b"# console-oracle golden v1\n"
        opener = mock.Mock(side_effect=AssertionError("cache-only mode attempted a download"))
        with mock.patch.dict(library_oracle.FAMILIES, rtc=hashlib.sha256(data).hexdigest()), tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / f"rtc-{hashlib.sha256(data).hexdigest()[:12]}.golden.tsv"
            path.write_bytes(data)
            self.assertEqual(library_oracle.fetch("rtc", Path(directory), opener, cache_only=True), path)
            opener.assert_not_called()

    def test_cache_only_distinguishes_a_missing_cache_file(self):
        opener = mock.Mock(side_effect=AssertionError("cache-only mode attempted a download"))
        with tempfile.TemporaryDirectory() as directory, self.assertRaises(library_oracle.CacheMiss) as raised:
            library_oracle.fetch("rtc", Path(directory), opener, cache_only=True)
        self.assertIn("rtc-", str(raised.exception))
        opener.assert_not_called()

    def test_cache_only_distinguishes_unreadable_and_inconsistent_files(self):
        data = b"# console-oracle golden v1\n"
        with mock.patch.dict(library_oracle.FAMILIES, rtc=hashlib.sha256(data).hexdigest()), tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / f"rtc-{hashlib.sha256(data).hexdigest()[:12]}.golden.tsv"
            path.write_bytes(data)
            with mock.patch.object(Path, "read_bytes", side_effect=PermissionError("denied")), self.assertRaises(SystemExit) as raised:
                library_oracle.fetch("rtc", Path(directory), cache_only=True)
            self.assertIn("cached measurements", str(raised.exception))
            self.assertIn("unreadable", str(raised.exception))
            path.write_bytes(b"incorrect")
            with self.assertRaises(SystemExit) as raised:
                library_oracle.fetch("rtc", Path(directory), cache_only=True)
            self.assertIn("do not match the pinned digest", str(raised.exception))

    def test_fetch_checks_the_pinned_digest_and_caches(self):
        data = b"# console-oracle golden v1\n"
        calls = []

        def opener(url, timeout):
            calls.append(url)
            return io.BytesIO(data)

        original = dict(library_oracle.FAMILIES)
        try:
            library_oracle.FAMILIES["rtc"] = hashlib.sha256(data).hexdigest()
            with tempfile.TemporaryDirectory() as directory:
                path = library_oracle.fetch("rtc", Path(directory), opener)
                self.assertEqual(path.read_bytes(), data)
                library_oracle.fetch("rtc", Path(directory), opener)
                self.assertEqual(len(calls), 1)
                self.assertIn(library_oracle.PROSPER, calls[0])
                library_oracle.FAMILIES["rtc"] = "0" * 64
                path.unlink()
                with self.assertRaises(SystemExit):
                    library_oracle.fetch("rtc", Path(directory), opener)
        finally:
            library_oracle.FAMILIES.clear()
            library_oracle.FAMILIES.update(original)


    def store(self, stored, rename):
        data = b"# console-oracle golden v1\n"
        with tempfile.TemporaryDirectory() as directory, mock.patch.object(library_oracle.time, "sleep"), \
                mock.patch.dict(library_oracle.FAMILIES, rtc=hashlib.sha256(data).hexdigest()):
            target = Path(directory) / "rtc.golden.tsv"
            if stored is not None:
                target.write_bytes(stored)
            with mock.patch.object(Path, "rename", lambda partial, path: rename(partial, path, data)):
                library_oracle.store("rtc", target, data)
            self.assertEqual([path.name for path in Path(directory).iterdir()], ["rtc.golden.tsv"])
            self.assertEqual(target.read_bytes(), data)

    def test_the_cache_only_ever_holds_a_complete_file(self):
        rename = Path.rename

        def publish(partial, path, data):
            self.assertEqual(partial.read_bytes(), data)
            rename(partial, path)

        for stored in (None, b"", b"older measurements"):
            with self.subTest(stored=stored):
                self.store(stored, publish)

    def test_a_file_from_another_run_is_kept_only_when_complete(self):
        def lose(partial, path, data):
            path.write_bytes(self.other)
            raise FileExistsError(str(path))

        for other, replaced in ((b"# console-oracle golden v1\n", 0), (b"older measurements", 1)):
            self.other = other
            with self.subTest(other=other), mock.patch.object(Path, "replace", autospec=True, side_effect=Path.replace) as replace:
                self.store(None, lose)
                self.assertEqual(replace.call_count, replaced)

    def test_a_refused_rename_without_a_complete_file_fails(self):
        def refuse(partial, path, data):
            raise PermissionError("denied")

        with self.assertRaises(PermissionError):
            self.store(None, refuse)

    def test_a_failed_write_leaves_no_partial_file(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "libc.golden.tsv"
            with self.assertRaises(TypeError):
                library_oracle.store("libc", path, "text instead of bytes")
            self.assertEqual(list(Path(directory).iterdir()), [])

    def test_a_file_another_run_stores_during_a_failed_download_is_used(self):
        with tempfile.TemporaryDirectory() as directory, mock.patch.dict(library_oracle.FAMILIES, libc=hashlib.sha256(b"good").hexdigest()), \
                mock.patch.object(library_oracle.time, "sleep"):
            path = Path(directory) / f"libc-{library_oracle.FAMILIES['libc'][:12]}.golden.tsv"

            def opener(url, timeout):
                path.write_bytes(b"good")
                raise library_oracle.urllib.error.URLError("timed out")

            self.assertEqual(library_oracle.fetch("libc", Path(directory), opener), path)

    def test_a_new_pin_leaves_the_file_of_the_old_one_in_place(self):
        with tempfile.TemporaryDirectory() as directory:
            paths = []
            for data in (b"older measurements", b"newer measurements"):
                with mock.patch.dict(library_oracle.FAMILIES, rtc=hashlib.sha256(data).hexdigest()):
                    paths.append(library_oracle.fetch("rtc", Path(directory), lambda url, timeout: io.BytesIO(data)))
            self.assertEqual([path.read_bytes() for path in paths], [b"older measurements", b"newer measurements"])

    def test_a_busy_cache_file_is_read_again(self):
        data = b"# console-oracle golden v1\n"
        with mock.patch.dict(library_oracle.FAMILIES, rtc=hashlib.sha256(data).hexdigest()), mock.patch.object(library_oracle.time, "sleep"), \
                mock.patch.object(Path, "read_bytes", side_effect=[PermissionError("in use"), data]):
            self.assertTrue(library_oracle.cached("rtc", Path("rtc.golden.tsv")))


class ModuleTests(unittest.TestCase):
    def test_required_modules_asks_the_replay_for_the_chain_it_resolves_through(self):
        run = Script(Done(0, "MODULE\tlibc.prx\nMODULE\tlibkernel.prx\nUNLOADABLE\tlibkernel.prx\tlibstdc++-6.dll not found\n", ""))
        self.assertEqual(library_oracle.required_modules("replay", "/m/unpatched", run), {"libc.prx": "", "libkernel.prx": "libstdc++-6.dll not found"})
        self.assertEqual(run.commands, [["replay", "--required-modules", "/m/unpatched"]])

    def test_required_modules_stays_quiet_about_a_replay_that_does_not_answer(self):
        run = Script(Done(2, "", "usage: replay MODULE_DIRECTORY ...\n"))
        self.assertIsNone(library_oracle.required_modules("replay", "/m/unpatched", run))

    def test_required_modules_stays_quiet_when_the_replay_cannot_be_started(self):
        run = Script(FileNotFoundError(2, "No such file or directory"))
        self.assertIsNone(library_oracle.required_modules("replay", "/m/unpatched", run))

    def test_absent_modules_names_the_chain_files_the_directory_lacks(self):
        with tempfile.TemporaryDirectory() as directory:
            (Path(directory) / "libc.prx").write_bytes(b"")
            (Path(directory) / "libScePosix.prx").mkdir()
            absent = library_oracle.absent_modules(directory, ["libc.prx", "libkernel_sys.prx", "libScePosix.prx"])
            self.assertEqual(absent, ["libkernel_sys.prx", "libScePosix.prx"])

    def test_the_warning_names_the_absent_files_and_the_directory(self):
        note = library_oracle.module_warning(["libkernel_sys.prx"], "/m/unpatched") or ""
        self.assertIn("libkernel_sys.prx is not in /m/unpatched", note)

    def test_there_is_no_warning_without_an_absent_file(self):
        self.assertIsNone(library_oracle.module_warning([], "/m/unpatched"))

    def test_a_run_without_a_missing_case_never_starts_the_replay_for_the_chain(self):
        run = Script(Done(0, "MODULE\tlibkernel_sys.prx\n", ""))
        self.assertIsNone(library_oracle.missing_warning("replay", "/m/unpatched", {"a": ("diff", "ret 0x1")}, run))
        self.assertEqual(run.commands, [])

    def test_a_missing_case_asks_the_replay_and_names_the_files_the_directory_lacks(self):
        run = Script(Done(0, "MODULE\tlibc.prx\nMODULE\tlibkernel_sys.prx\n", ""))
        with tempfile.TemporaryDirectory() as directory:
            (Path(directory) / "libc.prx").write_bytes(b"")
            note = library_oracle.missing_warning("replay", directory, {"a": ("missing", "scePthreadBarrierInit")}, run) or ""
            self.assertEqual(run.commands, [["replay", "--required-modules", directory]])
            self.assertIn(f"libkernel_sys.prx is not in {directory}", note)

    def test_a_missing_case_names_the_module_that_does_not_load_and_its_absent_runtime_libraries(self):
        run = Script(Done(0, "MODULE\tlibc.prx\nUNLOADABLE\tlibc.prx\tlibstdc++-6.dll, libgcc_s_seh-1.dll not found\n"
                             "MODULE\tlibScePosix.prx\nUNLOADABLE\tlibScePosix.prx\tnot found\n", ""))
        with tempfile.TemporaryDirectory() as directory:
            (Path(directory) / "libc.prx").write_bytes(b"")
            note = library_oracle.missing_warning("replay", directory, {"a": ("missing", "strtol")}, run) or ""
            self.assertIn(f"libScePosix.prx is not in {directory}", note)
            self.assertIn(f"libc.prx (libstdc++-6.dll, libgcc_s_seh-1.dll not found) in {directory} does not load", note)
            self.assertNotIn("libScePosix.prx (", note)

    def test_the_search_path_gets_no_empty_entry_when_the_variable_is_unset_or_empty(self):
        names = ("PATH", "LD_LIBRARY_PATH", "DYLD_LIBRARY_PATH")
        modules = Path("modules")
        separator = library_oracle.os.pathsep
        with mock.patch.dict(library_oracle.os.environ, {"OTHER": "kept"}, clear=True):
            copy = library_oracle.environment(modules)
            self.assertEqual({name: copy[name] for name in names}, dict.fromkeys(names, str(modules)))
            self.assertEqual(copy["OTHER"], "kept")
        with mock.patch.dict(library_oracle.os.environ, dict.fromkeys(names, ""), clear=True):
            copy = library_oracle.environment(modules)
            self.assertEqual({name: copy[name] for name in names}, dict.fromkeys(names, str(modules)))
        with mock.patch.dict(library_oracle.os.environ, dict.fromkeys(names, "first" + separator + "second"), clear=True):
            copy = library_oracle.environment(modules)
            self.assertEqual({name: copy[name] for name in names},
                             dict.fromkeys(names, str(modules) + separator + "first" + separator + "second"))


class OutputTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.replay_binary = Path(directory.name) / "library_oracle_replay"
        self.replay_binary.write_bytes(b"")
        environment = mock.patch.dict(library_oracle.os.environ, CI="")
        environment.start()
        self.addCleanup(environment.stop)

    def test_write_known_reports_a_non_ascii_path_as_utf8(self):
        from contextlib import redirect_stdout
        from unittest.mock import patch
        with tempfile.TemporaryDirectory() as directory:
            known = Path(directory) / "界" / "known.tsv"
            known.parent.mkdir()
            replay = Path(directory) / "library_oracle_replay"
            replay.write_bytes(b"")
            stdout = io.TextIOWrapper(io.BytesIO(), encoding="cp1252")
            with patch.object(library_oracle, "fetch", return_value=Path(directory) / "rtc.golden.tsv"), \
                    patch.object(library_oracle, "replay", return_value=({"rtc_case": ("diff", "ret 0x1")}, "compared 1")), \
                    patch.object(library_oracle, "case_ids", return_value={"rtc_case"}), redirect_stdout(stdout):
                result = library_oracle.main(["rtc", "--replay", str(replay), "--known", str(known), "--write-known"])
                stdout.flush()
            self.assertEqual(result, 0)
            self.assertEqual(known.read_text(encoding="utf-8"), "rtc_case\tdiff\n")
            self.assertIn(f"wrote 1 findings to {known}", stdout.buffer.getvalue().decode("utf-8"))

    def test_unstable_replay_never_writes_known_findings(self):
        with tempfile.TemporaryDirectory() as directory:
            golden = Path(directory) / "libc.golden.tsv"
            golden.write_text("a\tcall\n", encoding="utf-8")
            known = Path(directory) / "known.tsv"
            known.write_text("known\tmissing\treason\n", encoding="utf-8")
            with mock.patch.object(library_oracle, "fetch", return_value=golden), \
                    mock.patch.object(library_oracle, "replay", side_effect=SystemExit("unstable result")), \
                    mock.patch.object(library_oracle, "write_known") as write:
                with self.assertRaisesRegex(SystemExit, "unstable result"):
                    library_oracle.main(["libc", "--replay", str(self.replay_binary), "--known", str(known), "--write-known"])
            write.assert_not_called()

    def test_an_unavailable_download_skips_only_when_asked(self):
        error = library_oracle.urllib.error.URLError("timed out")
        with mock.patch.object(library_oracle, "fetch", side_effect=error), mock.patch.object(library_oracle, "replay") as replay, \
                mock.patch("sys.stdout", new_callable=io.StringIO) as stdout:
            self.assertEqual(library_oracle.main(["libc", "--replay", str(self.replay_binary), "--skip-offline"]), 77)
            self.assertEqual(stdout.getvalue(), "skipped, the libc measurements are not cached and could not be downloaded: <urlopen error timed out>\n")
            with self.assertRaises(library_oracle.urllib.error.URLError):
                library_oracle.main(["libc", "--replay", str(self.replay_binary)])
            replay.assert_not_called()

    def test_ci_retries_an_unavailable_download_and_then_fails(self):
        error = library_oracle.urllib.error.URLError("timed out")
        with tempfile.TemporaryDirectory() as directory, mock.patch.object(library_oracle.time, "sleep") as sleep, \
                mock.patch.object(library_oracle, "replay") as replay, mock.patch("sys.stdout", new_callable=io.StringIO):
            for ci, attempts in (("true", 5), ("", 1)):
                opener = mock.Mock(side_effect=error)
                sleep.reset_mock()
                with self.subTest(ci=ci), mock.patch.dict(library_oracle.os.environ, CI=ci, LIBRARY_ORACLE_CACHE=directory), \
                        mock.patch.object(library_oracle.fetch, "__defaults__", (opener,)):
                    arguments = ["libc", "--replay", str(self.replay_binary), "--skip-offline"]
                    if ci:
                        with self.assertRaises(library_oracle.urllib.error.URLError):
                            library_oracle.main(arguments)
                    else:
                        self.assertEqual(library_oracle.main(arguments), 77)
                    self.assertEqual(opener.call_count, attempts)
                    self.assertEqual([call.args[0] for call in sleep.call_args_list], [2, 5, 10, 20][:attempts - 1])
            replay.assert_not_called()

    def test_ci_uses_a_download_that_succeeds_on_a_retry(self):
        data = b"# console-oracle golden v1\n"
        overloaded = library_oracle.urllib.error.HTTPError("https://example.invalid", 503, "Backend.max_conn reached", {}, None)
        opener = mock.Mock(side_effect=[ConnectionResetError("reset"), overloaded, overloaded, overloaded, io.BytesIO(data)])
        with tempfile.TemporaryDirectory() as directory, mock.patch.object(library_oracle.time, "sleep"), \
                mock.patch.dict(library_oracle.os.environ, CI="true"), \
                mock.patch.dict(library_oracle.FAMILIES, rtc=hashlib.sha256(data).hexdigest()):
            self.assertEqual(library_oracle.fetch("rtc", Path(directory), opener).read_bytes(), data)
        self.assertEqual(opener.call_count, 5)

    def test_cache_only_reports_missing_families_and_preserves_available_failures(self):
        from contextlib import redirect_stdout
        with tempfile.TemporaryDirectory() as directory:
            golden = Path(directory) / "libc.golden.tsv"
            golden.write_text("a\tcall\n", encoding="utf-8")
            with mock.patch.object(library_oracle, "fetch", side_effect=[golden, library_oracle.CacheMiss("rtc-cache")]) as fetch, \
                    mock.patch.object(library_oracle, "replay", return_value=({"a": ("diff", "returned unequal")}, "compared 1 mismatched 1 skipped 0")), \
                    mock.patch.object(library_oracle, "case_ids", return_value={"a"}), \
                    mock.patch.object(library_oracle, "missing_warning", return_value=None), \
                    mock.patch("sys.stdout", new_callable=io.StringIO) as stdout:
                status = library_oracle.main(["libc", "rtc", "--cache-only", "--replay", str(self.replay_binary)])
            self.assertEqual(status, 1)
            self.assertIn("rtc: unrun, cache-only input is missing: rtc-cache", stdout.getvalue())
            self.assertIn("NEW diff\ta\treturned unequal", stdout.getvalue())
            self.assertTrue(all(call.kwargs["cache_only"] for call in fetch.call_args_list))

    def test_a_wrong_digest_fails_even_when_offline_skips(self):
        with tempfile.TemporaryDirectory() as directory, mock.patch.dict(library_oracle.os.environ, LIBRARY_ORACLE_CACHE=directory), \
                mock.patch.object(library_oracle.fetch, "__defaults__", (lambda url, timeout: io.BytesIO(b"changed"),)), \
                self.assertRaises(SystemExit) as raised:
            library_oracle.main(["libc", "--replay", str(self.replay_binary), "--skip-offline"])
        self.assertIn("do not match the pinned digest", str(raised.exception))

    def run_main(self, families, replies, arguments=()):
        with tempfile.TemporaryDirectory() as directory:
            golden = Path(directory) / "x.golden.tsv"
            golden.write_text("a\tcall\n", encoding="utf-8")
            known = Path(directory) / "known.tsv"
            known.write_text("known\tmissing\treason\n", encoding="utf-8")
            fetched = [golden if reply else library_oracle.urllib.error.URLError("timed out") for reply in replies]
            with mock.patch.object(library_oracle, "fetch", side_effect=fetched), \
                    mock.patch.object(library_oracle, "replay", side_effect=[reply for reply in replies if reply]), \
                    mock.patch.object(library_oracle, "missing_warning", return_value=None), \
                    mock.patch("sys.stdout", new_callable=io.StringIO) as stdout:
                status = library_oracle.main([*families, "--replay", str(self.replay_binary), "--known", str(known), *arguments])
        return status, stdout.getvalue()

    def test_a_family_that_cannot_be_downloaded_does_not_hide_a_mismatch(self):
        differs = ({"a": ("diff", "x")}, "compared 1 mismatched 1 skipped 0")
        matches = ({}, "compared 1 mismatched 0 skipped 0")
        for replies in ((differs, None), (None, differs)):
            status, output = self.run_main(["libc", "rtc"], replies, ["--skip-offline"])
            self.assertEqual(status, 1)
            self.assertIn("NEW diff\ta\tx", output)
        self.assertEqual(self.run_main(["libc", "rtc"], (matches, None), ["--skip-offline"])[0], 77)
        self.assertEqual(self.run_main(["libc", "rtc"], (matches, matches), ["--skip-offline"])[0], 0)
        self.assertEqual(self.run_main(["libc", "rtc"], (matches, None), ["--skip-offline", "--write-known"])[0], 77)
        self.assertEqual(self.run_main(["libc", "rtc"], (matches, matches), ["--skip-offline", "--write-known"])[0], 0)

    def test_conflicting_case_ids_name_both_families_in_either_order(self):
        first = ({"shared": ("diff", "first outcome")}, "compared 1 mismatched 1 skipped 0")
        second = ({"shared": ("throw", "second outcome")}, "compared 1 mismatched 1 skipped 0")
        for families, replies, expected in ((["libc", "rtc"], (first, second), ("libc", "rtc")),
                                            (["rtc", "libc"], (second, first), ("rtc", "libc"))):
            with self.subTest(families=families), mock.patch.object(library_oracle, "write_known") as write, \
                    self.assertRaises(SystemExit) as raised:
                self.run_main(families, replies, ["--write-known"])
            self.assertIn("shared", str(raised.exception))
            self.assertIn(expected[0], str(raised.exception))
            self.assertIn(expected[1], str(raised.exception))
            write.assert_not_called()

    def test_unique_case_ids_keep_the_existing_multi_family_report(self):
        first = ({"libc_case": ("diff", "first outcome")}, "compared 1 mismatched 1 skipped 0")
        second = ({"rtc_case": ("throw", "second outcome")}, "compared 1 mismatched 1 skipped 0")
        status, output = self.run_main(["libc", "rtc"], (first, second))
        self.assertEqual(status, 1)
        self.assertIn("NEW diff\tlibc_case\tfirst outcome", output)
        self.assertIn("NEW throw\trtc_case\tsecond outcome", output)

    def test_comparing_no_case_fails(self):
        for found in ({}, {"known": ("missing", "sceMissing")}):
            status, output = self.run_main(["libc"], ((found, "compared 0 mismatched 0 skipped 0"),))
            self.assertEqual(status, 1)
            self.assertIn("libc: no case was compared", output)
        with mock.patch.object(library_oracle, "write_known") as write:
            self.assertEqual(self.run_main(["libc"], (({}, "compared 0 mismatched 0 skipped 0"),), ["--write-known"])[0], 1)
            write.assert_not_called()
        self.assertEqual(self.run_main(["libc"], (({"known": ("missing", "sceMissing")}, "compared 1 mismatched 0 skipped 0"),))[0], 0)

    def test_write_known_refuses_a_replay_that_cannot_read_a_call(self):
        found = {"a": ("badspec", "0x1,0x2"), "known": ("diff", "x")}
        with mock.patch.object(library_oracle, "write_known") as write:
            status, output = self.run_main(["libc"], ((found, "compared 1 mismatched 1 skipped 1"),), ["--write-known"])
            write.assert_not_called()
        self.assertEqual(status, 1)
        self.assertIn("cannot read the arguments of 1 calls, the first is a;", output)

    def test_a_damaged_cache_file_that_cannot_be_replaced_fails(self):
        with tempfile.TemporaryDirectory() as directory, mock.patch.dict(library_oracle.os.environ, LIBRARY_ORACLE_CACHE=directory), \
                mock.patch.object(library_oracle.fetch, "__defaults__", (mock.Mock(side_effect=library_oracle.urllib.error.URLError("timed out")),)), \
                self.assertRaises(SystemExit) as raised:
            (Path(directory) / f"libc-{library_oracle.FAMILIES['libc'][:12]}.golden.tsv").write_bytes(b"damaged")
            library_oracle.main(["libc", "--replay", str(self.replay_binary), "--skip-offline"])
        self.assertIn("cannot be read or does not match the pinned digest, and could not be downloaded again", str(raised.exception))


class FamilySelectionTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.replay_binary = Path(directory.name) / "library_oracle_replay"
        self.replay_binary.write_bytes(b"")

    def test_duplicate_families_fail_before_fetch_replay_or_write(self):
        from contextlib import redirect_stderr
        with tempfile.TemporaryDirectory() as directory:
            known = Path(directory) / "known.tsv"
            known.write_text("known\tmissing\treason\n", encoding="utf-8")
            errors = io.StringIO()
            with mock.patch.object(library_oracle, "fetch") as fetch, \
                    mock.patch.object(library_oracle, "replay") as replay, \
                    mock.patch.object(library_oracle, "write_known") as write, redirect_stderr(errors), \
                    self.assertRaises(SystemExit) as raised:
                library_oracle.main(["libc", "libc", "--replay", str(self.replay_binary), "--known", str(known), "--write-known"])
            self.assertEqual(raised.exception.code, 2)
            self.assertIn("duplicate families: libc", errors.getvalue())
            fetch.assert_not_called()
            replay.assert_not_called()
            write.assert_not_called()

    def test_distinct_families_run_in_requested_order(self):
        with tempfile.TemporaryDirectory() as directory:
            first = Path(directory) / "rtc.tsv"
            second = Path(directory) / "libc.tsv"
            first.write_text("first\tcall\n", encoding="utf-8")
            second.write_text("second\tcall\n", encoding="utf-8")
            known = Path(directory) / "known.tsv"
            known.write_text("known\tmissing\treason\n", encoding="utf-8")
            with mock.patch.object(library_oracle, "fetch", side_effect=[first, second]) as fetch, \
                    mock.patch.object(library_oracle, "replay", side_effect=[({}, "compared 1"), ({}, "compared 1")]), \
                    mock.patch.object(library_oracle, "case_ids", side_effect=[{"first"}, {"second"}]), \
                    mock.patch.object(library_oracle, "missing_warning", return_value=None), \
                    mock.patch("sys.stdout", new_callable=io.StringIO):
                library_oracle.main(["rtc", "libc", "--replay", str(self.replay_binary), "--known", str(known)])
            self.assertEqual([call.args[0] for call in fetch.call_args_list], ["rtc", "libc"])


if __name__ == "__main__":
    unittest.main()
