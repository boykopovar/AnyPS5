import hashlib
import io
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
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
    def test_only_confirmed_matches_retire_known_findings(self):
        run = Script(Done(0, "MATCH\ta\nDIFF\tb\tf() ret\nSUMMARY\tcompared 2\tmismatched 1\tskipped 3\n", "RUN\ta\nRUN\tb\n"))
        findings, matches, _ = library_oracle.replay("replay", "modules", "x", set(), 5, run)
        known = {case: ("diff", "prior") for case in "acde"}
        new, _, stale = library_oracle.classify(known, findings, matches)
        self.assertEqual(stale, [("a", "diff", "prior")])
        self.assertEqual([case for case, *_ in new], ["b"])
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "scratch.tsv"
            library_oracle.write_known(path, known, findings, matches)
            self.assertEqual(set(library_oracle.load_known(path)), set("bcde"))

    def test_a_failed_attempt_cannot_confirm_a_match(self):
        run = Script(Done(3, "MATCH\ta\n", "RUN\ta\nRUN\tb\n"),
                     Done(0, "SUMMARY\tcompared 0\tmismatched 0\tskipped 2\n", ""))
        findings, matches, _ = library_oracle.replay("replay", "modules", "x", set(), 5, run)
        self.assertFalse(matches)
        self.assertEqual(set(findings), {"b"})

    def test_incomplete_or_conflicting_comparisons_stop(self):
        for records in ("", "MATCH\ta\nMATCH\ta\n", "MATCH\ta\nDIFF\ta\tf() ret\n"):
            run = Script(Done(0, records + "SUMMARY\tcompared 1\tmismatched 0\tskipped 0\n", "RUN\ta\n"))
            with self.subTest(records=records), self.assertRaises(SystemExit):
                library_oracle.replay("replay", "modules", "x", set(), 5, run)

    def test_short_and_repeated_rows_stop_before_replay(self):
        with tempfile.TemporaryDirectory() as directory:
            golden = Path(directory) / "x"
            for rows in ("a\tshort\n", "a\tlib\tf\t-\tret\tok\t1\t-\n" * 2):
                golden.write_text(rows, encoding="utf-8")
                with self.assertRaises(SystemExit):
                    library_oracle.case_ids(golden)

    def test_a_crash_is_recorded_and_the_case_skipped_on_the_next_run(self):
        run = Script(Done(3, "DIFF\ta\tf(i:1) ret console=0x1 anyps5=0x0\n", "RUN\ta\nRUN\tb\n"),
                     Done(0, "DIFF\ta\tf(i:1) ret console=0x1 anyps5=0x0\nSUMMARY\tcompared 1\tmismatched 1\tskipped 1\n", "RUN\ta\n"))
        findings, _, summary = library_oracle.replay("replay", "modules", "x.golden.tsv", {"s"}, 5, run)
        self.assertEqual(findings, {"a": ("diff", "f(i:1) ret console=0x1 anyps5=0x0"), "b": ("crash", "exit code 3")})
        self.assertEqual(summary, "compared 1 mismatched 1 skipped 1")
        self.assertEqual(run.commands[0][2:4], ["--skip", "s"])
        self.assertEqual(run.commands[1][2:4], ["--skip", "b,s"])

    def test_a_hang_is_recorded_from_the_last_started_case(self):
        run = Script(subprocess.TimeoutExpired("replay", 5, output=b"", stderr=b"RUN\tc\n"),
                     Done(0, "MISSING\td\tsceMissing\nSUMMARY\tcompared 0\tmismatched 0\tskipped 2\n", ""))
        findings, _, _ = library_oracle.replay("replay", "modules", "x.golden.tsv", set(), 5, run)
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

    def test_an_escaping_exception_is_recorded_with_its_message(self):
        run = Script(Done(3, "", "RUN\te\nterminate called after throwing an instance of 'std::runtime_error'\n  what():  bad packet\n"),
                     Done(0, "SUMMARY\tcompared 0\tmismatched 0\tskipped 1\n", ""))
        findings, _, _ = library_oracle.replay("replay", "modules", "x.golden.tsv", set(), 5, run)
        self.assertEqual(findings, {"e": ("throw", "bad packet")})

    def test_a_caught_exception_is_recorded_as_a_throw(self):
        run = Script(Done(0, "DIFF\tg\tsceAgcCbBranch(dcb:1024) threw 'reserved bits are set'\nSUMMARY\tcompared 1\tmismatched 1\tskipped 0\n", "RUN\tg\n"))
        findings, _, _ = library_oracle.replay("replay", "modules", "x.golden.tsv", set(), 5, run)
        self.assertEqual(findings, {"g": ("throw", "sceAgcCbBranch(dcb:1024) threw 'reserved bits are set'")})

    def test_a_failure_before_any_case_stops(self):
        run = Script(Done(139, "", "loader error\n"))
        with self.assertRaises(SystemExit):
            library_oracle.replay("replay", "modules", "x.golden.tsv", set(), 5, run)


class KnownTests(unittest.TestCase):
    def test_classify_separates_new_known_and_now_matching_findings(self):
        known = {"a": ("diff", "#1"), "b": ("crash", "#2"), "c": ("diff", "#3"), "e": ("crash", "#4"), "s": ("skip", "env")}
        findings = {"a": ("diff", "x"), "b": ("diff", "y"), "d": ("hang", "z"), "e": ("hang", "w")}
        new, expected, stale = library_oracle.classify(known, findings, {"a", "b", "c", "d", "e"})
        self.assertEqual([case for case, *_ in new], ["b", "d"])
        self.assertEqual([case for case, *_ in expected], ["a", "e"])
        self.assertEqual(stale, [("c", "diff", "#3")])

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
            path.write_text("a\tdiff\t#1\nb\tcrash\t#2\n", encoding="utf-8-sig")
            known = library_oracle.load_known(path)
            self.assertEqual(known, {"a": ("diff", "#1"), "b": ("crash", "#2")})
            new, expected, stale = library_oracle.classify(known, {"a": ("diff", "x")}, {"a"})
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
            path.write_text("libc-unobserved\tdiff\tpreserve\nlibc-pass\tdiff\tnow matches\nlibc-change\tdiff\tkeep reason\nkernel-case\tcrash\tunrun reason\nskipped-case\tskip\tenvironment\n",
                            encoding="utf-8")
            golden = Path(directory) / "libc.golden.tsv"
            cases = ("libc-pass", "libc-change", "libc-new", "skipped-case")
            rows = "".join(f"{case}\tlib\tf\t-\tret\tok\t1\t-\n" for case in cases)
            golden.write_text(rows + "libc-unobserved\tlib\tf\t-\tnone\tok\t0\t-\n", encoding="utf-8")
            findings = {"libc-change": ("throw", "new detail"), "libc-new": ("diff", "new finding")}
            with mock.patch.object(library_oracle, "fetch", return_value=golden) as fetch, \
                 mock.patch.object(library_oracle, "replay", return_value=(findings, {"libc-pass"}, "compared 3")) as replay, \
                 mock.patch("sys.stdout", new_callable=io.StringIO):
                result = library_oracle.main(["libc", "--known", str(path), "--replay", "unused", "--write-known"])
            self.assertEqual(result, 0)
            self.assertEqual(fetch.call_args.args[0], "libc")
            self.assertEqual(replay.call_args.args[3], {"skipped-case"})
            self.assertEqual(library_oracle.load_known(path), {
                "kernel-case": ("crash", "unrun reason"),
                "libc-unobserved": ("diff", "preserve"),
                "libc-change": ("throw", "keep reason"),
                "libc-new": ("diff", ""),
                "skipped-case": ("skip", "environment"),
            })

    def test_write_known_without_replayed_cases_preserves_existing_findings(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "known.tsv"
            known = {"unrun": ("crash", "reason"), "skip": ("skip", "environment")}
            library_oracle.write_known(path, known, {}, set())
            self.assertEqual(library_oracle.load_known(path), known)

    def test_the_committed_known_file_parses(self):
        known = library_oracle.load_known(library_oracle.HERE / "known.tsv")
        self.assertTrue(known)
        self.assertTrue(all(reason for _, reason in known.values()))


class FetchTests(unittest.TestCase):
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
                    patch.object(library_oracle, "replay", return_value=({"rtc_case": ("diff", "ret 0x1")}, set(), "compared 1")), \
                    patch.object(library_oracle, "case_ids", return_value={"rtc_case"}), redirect_stdout(stdout):
                result = library_oracle.main(["rtc", "--replay", str(replay), "--known", str(known), "--write-known"])
                stdout.flush()
            self.assertEqual(result, 0)
            self.assertEqual(known.read_text(encoding="utf-8"), "rtc_case\tdiff\n")
            self.assertIn(f"wrote 1 findings to {known}", stdout.buffer.getvalue().decode("utf-8"))


if __name__ == "__main__":
    unittest.main()
