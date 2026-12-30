import os
import subprocess
from pathlib import Path
import contextlib
import html
import io
import json
import sys
import tempfile
import unittest
import unittest.mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import sanitizer_report

REPOSITORY = Path(__file__).resolve().parents[2]
KNOWN_FAILURES = REPOSITORY / ".github" / "sanitizer-known-failures.txt"


def case(name, status="run", body=""):
    return f'<testcase name="{name}" classname="{name}" time="0.1" status="{status}">{body}</testcase>'


def suite(*cases):
    return f'<testsuite name="(empty)" tests="{len(cases)}">' + "".join(cases) + "</testsuite>"


class SanitizerReportTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)

    def write(self, text, name="ctest.xml"):
        path = Path(self.directory.name) / name
        path.write_text(text, encoding="utf-8")
        return path

    def run_main(self, *args):
        stdout, stderr = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            code = sanitizer_report.main([str(arg) for arg in args])
        return code, stdout.getvalue(), stderr.getvalue()

    def test_sanitizer_requires_known(self):
        path = self.write(suite(case("ok")))
        with contextlib.redirect_stdout(io.StringIO()) as output, \
                contextlib.redirect_stderr(io.StringIO()) as errors, self.assertRaises(SystemExit) as raised:
            sanitizer_report.main([str(path), "--sanitizer", "address"])
        self.assertEqual(raised.exception.code, 2)
        self.assertEqual(output.getvalue(), "")
        self.assertIn("--sanitizer needs --known", errors.getvalue())

    def test_stdout_and_stderr_have_separate_diagnostic_lines(self):
        split = "<system-out>ERROR: Address</system-out><system-err>Sanitizer: overflow</system-err>"
        whole = "<system-out>progress</system-out><system-err>ERROR: AddressSanitizer: overflow</system-err>"
        path = self.write(suite(case("split", body=split), case("whole", body=whole)))
        self.assertEqual(sanitizer_report.results(path), {"split": "passed", "whole": "failed"})


    def test_main_uses_one_junit_parse_for_outcomes_and_diagnostics(self):
        path = self.write(suite(case("broken", "fail", '<system-err>ERROR: AddressSanitizer: sample</system-err>')))
        original_parse = sanitizer_report.ET.parse
        with unittest.mock.patch.object(sanitizer_report.ET, "parse", wraps=original_parse) as parse:
            code, stdout, stderr = self.run_main(path, "--json")
        self.assertEqual((code, stderr), (1, ""))
        self.assertEqual(json.loads(stdout)["tests"][0]["report"], "ERROR: AddressSanitizer: sample")
        parse.assert_called_once_with(path)

    def test_passing_ctest_cases_with_sanitizer_findings_fail_the_run(self):
        undefined = r"D:\build folder\src\value.cpp:12:3: runtime error: shift exponent 64"
        path = self.write(suite(
            case("undefined", body=f"<system-err>{undefined}</system-err>"),
            case("address", body="<system-out>==41==ERROR: AddressSanitizer: invalid access</system-out>"),
            case("thread", body="<system-err>WARNING: ThreadSanitizer: data race</system-err>"),
            case("application", body="<system-out>runtime error: invalid fixture argument</system-out>"),
            case("clock", body="<system-out>12:34:56: runtime error: invalid fixture argument</system-out>"),
            case("date_time", body="<system-out>2026-12-03T12:34:56: runtime error: invalid fixture argument</system-out>"),
            case("skipped", body='<skipped message="SKIP_RETURN_CODE=77"/>'),
        ))
        code, stdout, stderr = self.run_main(path, "--json")
        self.assertEqual((code, stderr), (1, ""))
        data = json.loads(stdout)
        self.assertTrue(data["unexpected_failure"])
        self.assertEqual({test["name"]: test["outcome"] for test in data["tests"]},
                         {"undefined": "failed", "address": "failed", "thread": "failed", "application": "passed",
                          "clock": "passed", "date_time": "passed", "skipped": "skipped"})
        self.assertEqual(data["tests"][-1]["report"], undefined)

    def test_timestamped_application_logs_do_not_fail_a_passing_test(self):
        for prefix in ("[INFO] 12:34:56", "  12:34:56", "[INFO]: 2026-12-03T12:34:56", "[INFO]12:34:56",
                       "[INFO]-12:34:56", "[INFO] 12:34:56:123", "[INFO]-2026-12-03T12:34:56:123",
                       "[INFO] 12:34:56.123", "[INFO] 12:34:56,123"):
            with self.subTest(prefix=prefix):
                path = self.write(suite(case("application", body=(
                    f"<system-out>{prefix}: runtime error: invalid fixture argument</system-out>"
                ))))
                code, stdout, stderr = self.run_main(path, "--json")
                self.assertEqual((code, stderr), (0, ""))
                self.assertEqual(json.loads(stdout)["tests"][0]["outcome"], "passed")

    def test_timestamped_application_log_does_not_hide_ctest_failure(self):
        log = "[INFO] 12:34:56: runtime error: invalid fixture argument"
        diagnostic = "code.cc:12:3: runtime error: saw 12:34:56: runtime error: text"
        fallback = "runtime error: signed integer overflow"
        junit = self.write(suite(
            case("unit", "fail", f'<failure message="Timeout"/><system-out>{log}\n</system-out>'),
            case("source", "fail", f'<failure message="Failed"/><system-out>{diagnostic}</system-out>'),
            case("fallback", "fail", f'<failure message="Failed"/><system-out>{log}\n{fallback}</system-out>'),
        ))
        summary = self.write("", "summary.md")
        code, stdout, stderr = self.run_main(junit, "--json", "--summary", summary)
        self.assertEqual((code, stderr), (1, ""))
        self.assertEqual({test["name"]: test["report"] for test in json.loads(stdout)["tests"]},
                         {"unit": None, "source": diagnostic, "fallback": fallback})
        markdown = summary.read_text(encoding="utf-8")
        self.assertIn("| `unit` | Timeout |", markdown)
        self.assertIn(f"| `source` | {diagnostic} |", markdown)
        self.assertIn(f"| `fallback` | {fallback} |", markdown)

    def test_runtime_error_can_reference_a_log_timestamp(self):
        report = r"D:\build folder\src\value.cpp:12:3: runtime error: saw log entry 12:34:56: runtime error: text"
        path = self.write(suite(case("undefined", body=f"<system-err>{report}</system-err>")))
        code, stdout, stderr = self.run_main(path, "--json")
        self.assertEqual((code, stderr), (1, ""))
        self.assertEqual(json.loads(stdout)["tests"][0]["report"], report)

    def test_numeric_suffix_on_a_source_path_is_not_a_log_timestamp(self):
        report = r"D:\build folder\src\value-12:34:56: runtime error: shift exponent 64"
        path = self.write(suite(case("undefined", body=f"<system-err>{report}</system-err>")))
        code, stdout, stderr = self.run_main(path, "--json")
        self.assertEqual((code, stderr), (1, ""))
        self.assertEqual(json.loads(stdout)["tests"][0]["report"], report)

    def test_json_stdout_may_not_be_the_summary_file_or_a_hard_link_to_it(self):
        junit = self.write(suite(case("unit", "fail", '<failure message="Failed"/>')))
        summary = self.write("", "summary.md")
        for target in (summary, Path(self.directory.name) / "link.md"):
            if target != summary:
                os.link(summary, target)
            with self.subTest(target=target.name), open(target, "a", encoding="utf-8") as redirected:
                completed = subprocess.run([sys.executable, str(Path(sanitizer_report.__file__)), str(junit),
                                            "--json", "--summary", str(summary)],
                                           stdout=redirected, stderr=subprocess.PIPE, timeout=10)
            self.assertEqual(completed.returncode, 2, completed.stderr.decode("utf-8"))
            self.assertIn(b"must not be the same file as stdout", completed.stderr)
        self.assertEqual(summary.read_text(encoding="utf-8"), "")

    def test_json_stdout_to_a_different_file_still_writes_both_outputs(self):
        junit = self.write(suite(case("unit", "fail", '<failure message="Failed"/>')))
        summary = self.write("", "summary.md")
        other = self.write("", "stdout.json")
        with open(other, "a", encoding="utf-8") as redirected:
            completed = subprocess.run([sys.executable, str(Path(sanitizer_report.__file__)), str(junit),
                                        "--json", "--summary", str(summary)],
                                       stdout=redirected, stderr=subprocess.PIPE, timeout=10)
        self.assertEqual(completed.returncode, 1, completed.stderr.decode("utf-8"))
        self.assertIn('"unexpected_failure": true', other.read_text(encoding="utf-8"))
        self.assertIn("| `unit` |", summary.read_text(encoding="utf-8"))

    def test_summary_is_preferred_in_json_and_markdown(self):
        summary = "SUMMARY: AddressSanitizer: heap-buffer-overflow in Inspect"
        path = self.write(suite(case("address", body=(
            "<system-out>==41==ERROR: AddressSanitizer: heap-buffer-overflow\n"
            f"{summary}</system-out>"
        ))))
        code, stdout, stderr = self.run_main(path, "--json")
        self.assertEqual((code, stderr), (1, ""))
        self.assertEqual(json.loads(stdout)["tests"][0]["report"], summary)
        code, stdout, stderr = self.run_main(path)
        self.assertEqual((code, stderr), (1, ""))
        self.assertIn(f"| `address` | {summary} |", stdout)

    def test_recoverable_sanitizer_finding_can_be_known(self):
        path = self.write(suite(case("known", body="<system-err>src.cc:2:4: runtime error: signed overflow</system-err>")))
        known = self.write_known("known undefined tracked finding")
        code, stdout, stderr = self.run_main(path, "--known", known, "--sanitizer", "undefined")
        self.assertEqual((code, stderr), (0, ""))
        self.assertIn("0 passed, 0 skipped, 1 failed (1 known)", stdout)

    def test_classifies_passed_skipped_failed_and_not_run_tests(self):
        path = self.write(suite(
            case("passes"),
            case("fails", "fail", '<failure message=""/>'),
            case("skips", "run", '<skipped message="SKIP_RETURN_CODE=77"/>'),
            case("never_built", "notrun"),
            case("switched_off", "disabled"),
        ))
        self.assertEqual(sanitizer_report.results(path), {
            "passes": "passed", "fails": "failed", "skips": "skipped", "never_built": "notrun", "switched_off": "skipped",
        })

    def test_not_run_tests_are_skips_only_with_a_ctest_skip_status(self):
        path = self.write(suite(
            case("skip_code", "notrun", '<skipped message="SKIP_RETURN_CODE=77"/><system-out>skipped, no display</system-out>'),
            case("skip_regex", "notrun", '<skipped message="SKIP_REGULAR_EXPRESSION_MATCHED"/>'),
            case("missing", "notrun", '<skipped message="Unable to find executable"/>'
                                      '<system-out>Unable to find executable: build/tests/missing_tests</system-out>'),
            case("no_message", "notrun", "<skipped/>"),
        ))
        self.assertEqual(sanitizer_report.results(path), {
            "skip_code": "skipped", "skip_regex": "skipped", "missing": "notrun", "no_message": "notrun",
        })
        code, stdout, _ = self.run_main(path)
        self.assertEqual(code, 1)
        self.assertIn("4 tests: 0 passed, 2 skipped, 2 failed.", stdout)

    def test_ctest_skip_does_not_hide_a_sanitizer_finding(self):
        skip_code = '<skipped message="SKIP_RETURN_CODE=77"/>'
        skip_regex = '<skipped message="SKIP_REGULAR_EXPRESSION_MATCHED"/>'
        overflow = "setup.cpp:10:15: runtime error: signed integer overflow"
        summary = "SUMMARY: UndefinedBehaviorSanitizer: undefined-behavior setup.cpp:10:15"
        path = self.write(suite(
            case("code", "notrun", skip_code + f"<system-out>{overflow}</system-out>"),
            case("regex", "notrun", skip_regex + f"<system-out>device unavailable\n{summary}</system-out>"),
            case("clean", "notrun", skip_code + "<system-out>runtime error: device unavailable</system-out>"),
        ))
        output = Path(self.directory.name) / "summary.md"
        code, stdout, stderr = self.run_main(path, "--json", "--summary", output)
        self.assertEqual((code, stderr), (1, ""))
        tests = json.loads(stdout)["tests"]
        self.assertEqual([(test["name"], test["outcome"], test["unexpected"]) for test in tests],
                         [("clean", "skipped", False), ("code", "failed", True), ("regex", "failed", True)])
        markdown = output.read_text(encoding="utf-8")
        self.assertIn("3 tests: 0 passed, 1 skipped, 2 failed.", markdown)
        self.assertIn(f"| `code` | {overflow} |", markdown)
        self.assertIn(f"| `regex` | {summary} |", markdown)

    def test_unrun_and_disabled_tests_keep_their_status(self):
        output = "<system-out>ERROR: AddressSanitizer: invalid access</system-out>"
        path = self.write(suite(
            case("missing", "notrun", '<skipped message="Unable to find executable"/>' + output),
            case("disabled", "disabled", output),
            case("skipped", "run", "<skipped/>" + output),
        ))
        self.assertEqual(sanitizer_report.results(path), {
            "missing": "notrun", "disabled": "skipped", "skipped": "skipped",
        })

    def test_known_failure_cannot_hide_a_test_that_did_not_run(self):
        path = self.write(suite(
            case("fiber", "notrun", '<skipped message="Unable to find executable"/>'),
            case("switch", "fail", "<failure/>"),
            case("intentional", "notrun", '<skipped message="SKIP_RETURN_CODE=77"/>'),
        ))
        known = self.write_known("fiber address missing executable", "switch address stack switch")
        code, stdout, _ = self.run_main(path, "--known", known, "--sanitizer", "address")
        self.assertEqual(code, 1)
        self.assertIn("| Failed test |\n| - |\n| `fiber` |", stdout)
        self.assertIn("| `switch` | stack switch |", stdout)
        code, stdout, _ = self.run_main(path, "--known", known, "--sanitizer", "address", "--json")
        self.assertEqual(code, 1)
        data = json.loads(stdout)
        self.assertEqual([(test["name"], test["outcome"], test["unexpected"]) for test in data["tests"]],
                         [("fiber", "failed", True), ("intentional", "skipped", False), ("switch", "failed", False)])

    def test_unknown_ctest_status_is_not_counted_as_passed(self):
        for status in ("garbage", "RUN", "", "skippedd"):
            with self.subTest(status=status):
                path = self.write(suite(case("untrusted", status)))
                code, stdout, stderr = self.run_main(path)
                self.assertEqual(code, 2)
                self.assertEqual(stdout, "")
                self.assertIn("invalid testcase status", stderr)

    def test_a_test_listed_twice_is_rejected(self):
        summary = self.write("", "summary.md")
        for cases in ((case("fiber", "fail", "<failure/>"), case("fiber")),
                      (case("fiber"), case("fiber", "fail", "<failure/>")),
                      (case("fiber"), case("fiber"))):
            with self.subTest(cases=cases):
                code, stdout, stderr = self.run_main(self.write(suite(*cases)), "--summary", summary)
                self.assertEqual(code, 2)
                self.assertEqual(stdout, "")
                self.assertIn("testcase fiber is listed more than once", stderr)
        nested = ('<testsuites><testsuite name="a">' + case("fiber", "fail", "<failure/>")
                  + '</testsuite><testsuite name="b">' + case("fiber") + "</testsuite></testsuites>")
        code, _, _ = self.run_main(self.write(nested))
        self.assertEqual(code, 2)
        self.assertEqual(summary.read_text(encoding="utf-8"), "")

    def test_summary_counts_and_sorts_the_failed_tests(self):
        text, failing = sanitizer_report.summarize("ASan", {"b": "failed", "a": "failed", "c": "passed", "d": "skipped"})
        self.assertTrue(failing)
        self.assertEqual(text, "### ASan\n\n4 tests: 1 passed, 1 skipped, 2 failed.\n\n"
                               "| Failed test |\n| - |\n| `a` |\n| `b` |\n\n")

    def test_summary_without_failures_has_no_table(self):
        text, failing = sanitizer_report.summarize("ASan", {"a": "passed"})
        self.assertFalse(failing)
        self.assertNotIn("| Failed test |", text)

    def test_exit_code_follows_the_failed_tests(self):
        self.assertEqual(self.run_main(self.write(suite(case("passes"))))[0], 0)
        code, stdout, _ = self.run_main(self.write(suite(case("fails", "fail", '<failure message=""/>'))))
        self.assertEqual(code, 1)
        self.assertIn("| `fails` |", stdout)

    def test_unreadable_reports_exit_with_2(self):
        for text in ("<results/>", suite('<testcase status="run"/>'), "not xml"):
            with self.subTest(text=text):
                path = self.write(text)
                code, stdout, stderr = self.run_main(path)
                self.assertEqual(code, 2)
                self.assertEqual(stdout, "")
                self.assertTrue(stderr.startswith("sanitizer_report: "))
                self.assertIn(str(path), stderr)
        code, _, stderr = self.run_main(Path(self.directory.name) / "missing.xml")
        self.assertEqual(code, 2)

    def test_a_report_without_tests_is_rejected(self):
        summary = self.write("", "summary.md")
        for text in (suite(), '<testsuites><testsuite name="(empty)" tests="0"/></testsuites>'):
            with self.subTest(text=text):
                code, stdout, stderr = self.run_main(self.write(text), "--summary", summary)
                self.assertEqual(code, 2)
                self.assertEqual(stdout, "")
                self.assertIn("lists no tests", stderr)
        self.assertEqual(summary.read_text(encoding="utf-8"), "")

    def test_summary_file_is_appended_to(self):
        summary = self.write("existing\n", "summary.md")
        code, stdout, _ = self.run_main(self.write(suite(case("passes"))), "--title", "Nightly", "--summary", summary)
        self.assertEqual(code, 0)
        self.assertEqual(summary.read_text(encoding="utf-8"), "existing\n" + stdout)
        self.assertTrue(stdout.startswith("### Nightly\n"))

    def test_summary_write_failure_is_reported_without_a_successful_report(self):
        summary = Path(self.directory.name) / "missing" / "summary.md"
        code, stdout, stderr = self.run_main(self.write(suite(case("passes"))), "--summary", summary)
        self.assertEqual(code, 2)
        self.assertEqual(stdout, "")
        self.assertIn(summary.name, stderr)
        self.assertTrue(stderr.startswith("sanitizer_report: "))
        self.assertNotIn("Traceback", stderr)

    def test_summary_symlink_loop_resolution_failure_exits_with_2(self):
        junit = self.write(suite(case("passes")), "report.xml")
        summary = Path(self.directory.name) / "summary_mock.md"
        with unittest.mock.patch.object(Path, "resolve", side_effect=RuntimeError("Symlink loop from 'summary_mock.md'")):
            code, stdout, stderr = self.run_main(junit, "--summary", summary)
            self.assertEqual(code, 2)
            self.assertEqual(stdout, "")
            self.assertTrue(stderr.startswith("sanitizer_report: "))

        loop_a = Path(self.directory.name) / "loop_a.md"
        loop_b = Path(self.directory.name) / "loop_b.md"
        try:
            loop_a.symlink_to(loop_b)
            loop_b.symlink_to(loop_a)
        except OSError:
            return
        code, stdout, stderr = self.run_main(junit, "--summary", loop_a)
        self.assertEqual(code, 2)
        self.assertEqual(stdout, "")
        self.assertTrue(stderr.startswith("sanitizer_report: "))

    def test_undecodable_known_file_names_the_file(self):
        known = Path(self.directory.name) / "known.txt"
        known.write_bytes(b"\xff\xfe fiber address stack switch\n")
        junit = self.write(suite(case("fiber")))
        code, stdout, stderr = self.run_main(junit, "--known", known, "--sanitizer", "address")
        self.assertEqual(code, 2)
        self.assertEqual(stdout, "")
        self.assertIn(str(known), stderr)
        self.assertTrue(stderr.startswith("sanitizer_report: "))
        self.assertNotIn("Traceback", stderr)

    def write_known(self, *lines):
        return self.write("\n".join(lines) + "\n", "known.txt")

    def test_known_failures_apply_only_to_the_selected_sanitizers(self):
        known = self.write_known(
            "fiber address stack switch",
            "",
            "racy thread interceptor gap",
            "both address,undefined shared   reason  ",
        )
        self.assertEqual(sanitizer_report.load_known(known, ["address", "undefined"]),
                         {"fiber": "stack switch", "both": "shared   reason"})
        self.assertEqual(sanitizer_report.load_known(known, ["thread"]), {"racy": "interceptor gap"})

    def test_a_test_known_under_two_selected_sanitizers_keeps_both_reasons(self):
        known = self.write_known("fiber address stack switch", "fiber undefined misaligned load", "fiber thread interceptor gap")
        self.assertEqual(sanitizer_report.load_known(known, ["address", "undefined"]), {"fiber": "stack switch; misaligned load"})
        self.assertEqual(sanitizer_report.load_known(known, ["undefined"]), {"fiber": "misaligned load"})

    def test_utf8_bom_does_not_change_the_first_known_test_name(self):
        known = self.write("\ufefffiber address stack switch\n", "known.txt")
        self.assertEqual(sanitizer_report.load_known(known, ["address"]), {"fiber": "stack switch"})
        self.assertEqual(sanitizer_report.load_known(known, ["thread"]), {})
        junit = self.write(suite(case("fiber", "fail", '<failure message=""/>')))
        self.assertEqual(self.run_main(junit, "--known", known, "--sanitizer", "address")[0], 0)
        self.assertEqual(self.run_main(junit, "--known", known, "--sanitizer", "thread")[0], 1)

    def test_known_failures_move_to_their_own_table_and_keep_the_run_passing(self):
        found = {"fiber": "failed", "new_bug": "failed", "ok": "passed"}
        text, failing = sanitizer_report.summarize("ASan", found, {"fiber": "guest stack | switch"})
        self.assertTrue(failing)
        self.assertIn("3 tests: 1 passed, 0 skipped, 2 failed (1 known).", text)
        self.assertIn("| Failed test |\n| - |\n| `new_bug` |\n", text)
        self.assertIn("| Known failure | Reason |\n| - | - |\n| `fiber` | guest stack \\| switch |\n", text)
        text, failing = sanitizer_report.summarize("ASan", {"fiber": "failed", "ok": "passed"}, {"fiber": "guest stack switch"})
        self.assertFalse(failing)
        self.assertNotIn("| Failed test |", text)

    def test_main_passes_when_every_failure_is_known(self):
        junit = self.write(suite(case("fiber", "fail", '<failure message=""/>'), case("ok")))
        known = self.write_known("fiber address stack switch")
        self.assertEqual(self.run_main(junit, "--known", known, "--sanitizer", "address")[0], 0)
        self.assertEqual(self.run_main(junit, "--known", known, "--sanitizer", "thread")[0], 1)

    def test_known_needs_a_sanitizer(self):
        known = self.write_known("")
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as raised:
            sanitizer_report.main([str(self.write(suite(case("ok")))), "--known", str(known)])
        self.assertEqual(raised.exception.code, 2)

    def test_malformed_known_failures_are_rejected_with_their_line(self):
        broken = [
            ("fiber address",),
            ("fiber",),
            ("fiber memory stack switch",),
            ("fiber address, stack switch",),
            ("fiber ,address stack switch",),
            ("fiber address stack switch", "fiber address again"),
            ("ok address fine", "fiber address,address twice"),
        ]
        junit = self.write(suite(case("ok")))
        for lines in broken:
            with self.subTest(lines=lines):
                code, _, stderr = self.run_main(junit, "--known", self.write_known(*lines), "--sanitizer", "address")
                self.assertEqual(code, 2)
                self.assertIn(f"known.txt:{len(lines)}: ", stderr)
        code, _, _ = self.run_main(junit, "--known", Path(self.directory.name) / "missing.txt", "--sanitizer", "address")
        self.assertEqual(code, 2)

    def test_known_failures_that_pass_or_did_not_run_are_listed_without_failing(self):
        found = {"fixed": "passed", "still_broken": "failed", "skipped_now": "skipped"}
        known = {"fixed": "was broken", "still_broken": "stack switch", "skipped_now": "device", "renamed": "old name"}
        text, failing = sanitizer_report.summarize("ASan", found, known)
        self.assertFalse(failing)
        self.assertIn("| Listed as known but passed | Reason |\n| - | - |\n| `fixed` | was broken |\n", text)
        self.assertIn("| Listed as known but not in this run |\n| - |\n| `renamed` |\n", text)
        self.assertNotIn("`skipped_now`", text)

    def test_no_stale_tables_when_every_known_failure_still_fails(self):
        text, _ = sanitizer_report.summarize("ASan", {"fiber": "failed"}, {"fiber": "stack switch"})
        self.assertNotIn("Listed as known but", text)

    def test_first_report_prefers_the_summary_then_the_error_then_a_runtime_error(self):
        asan = ("==7==ERROR: AddressSanitizer: heap-buffer-overflow on address 0x60d0\n"
                "READ of size 16\n"
                "SUMMARY: AddressSanitizer: heap-buffer-overflow (/build/tests/x+0x12) in Inspect\n")
        self.assertEqual(sanitizer_report.first_report(asan),
                         "SUMMARY: AddressSanitizer: heap-buffer-overflow (/build/tests/x+0x12) in Inspect")
        self.assertEqual(sanitizer_report.first_report("==7==ERROR: LeakSanitizer: detected memory leaks\n"),
                         "ERROR: LeakSanitizer: detected memory leaks")
        self.assertEqual(sanitizer_report.first_report("WARNING: ThreadSanitizer: data race (pid=9)\n"),
                         "WARNING: ThreadSanitizer: data race (pid=9)")
        self.assertEqual(sanitizer_report.first_report("start\n/src/Copy.cpp:35:16: runtime error: null pointer passed as argument 2\n"),
                         "/src/Copy.cpp:35:16: runtime error: null pointer passed as argument 2")
        self.assertEqual(sanitizer_report.first_report("FAIL: plain assertion\n"), "")

    def test_fatal_thread_sanitizer_startup_report(self):
        line = 'FATAL: ThreadSanitizer: unexpected memory mapping 0x1000-0x2000'
        self.assertEqual(sanitizer_report.first_report(line + '\n'), line)

    def test_a_bare_deadly_signal_is_reported_after_the_other_diagnostics(self):
        self.assertEqual(sanitizer_report.first_report("AddressSanitizer:DEADLYSIGNAL\r\nAddressSanitizer:DEADLYSIGNAL\r\n"),
                         "AddressSanitizer:DEADLYSIGNAL")
        self.assertEqual(sanitizer_report.first_report("AddressSanitizer:DEADLYSIGNAL\n"
                                                       "SUMMARY: AddressSanitizer: stack-overflow\n"),
                         "SUMMARY: AddressSanitizer: stack-overflow")

    def test_first_report_keeps_source_paths_with_spaces(self):
        locations = (r"D:\build folder\src\value.cpp:12:3", "/build folder/src/value.cpp:12:3",
                     "/build \u03a9 folder/src/value.cpp:12:3")
        for location in locations:
            report = location + ": runtime error: signed integer overflow"
            with self.subTest(location=location):
                self.assertEqual(sanitizer_report.first_report("startup log\n" + report + "\nstack frame\n"), report)

    def test_cli_keeps_source_paths_in_json_and_markdown(self):
        report = r"D:\build folder\src\value.cpp:12:3: runtime error: shift exponent 64"
        junit = self.write(suite(case("overflow", "fail", '<failure/><system-err>' + html.escape(report) + '</system-err>')))
        original = junit.read_bytes()
        summary = self.write("existing summary\n", "summary.md")
        code, stdout, stderr = self.run_main(junit, "--json", "--summary", summary)
        self.assertEqual(code, 1)
        self.assertEqual(stderr, "")
        self.assertEqual(json.loads(stdout)["tests"][0]["report"], report)
        self.assertIn("| `overflow` | " + report + " |", summary.read_text(encoding="utf-8"))
        self.assertEqual(junit.read_bytes(), original)

    def test_first_report_is_shortened(self):
        report = sanitizer_report.first_report("SUMMARY: AddressSanitizer: " + "x" * 400)
        self.assertEqual(len(report), sanitizer_report.REPORT_LENGTH)
        self.assertTrue(report.endswith("..."))

    def test_failed_tests_show_their_first_report(self):
        junit = self.write(suite(
            case("overread", "fail", '<failure message=""/><system-out>SUMMARY: AddressSanitizer: heap-buffer-overflow in A|B</system-out>'),
            case("plain", "fail", '<failure message=""/><system-out>FAIL: assertion</system-out>'),
            case("ub", "fail", '<failure message=""/><system-err>/a.cpp:1:2: runtime error: shift exponent 64</system-err>'),
        ))
        self.assertEqual(sanitizer_report.reports(junit), {
            "overread": "SUMMARY: AddressSanitizer: heap-buffer-overflow in A|B",
            "ub": "/a.cpp:1:2: runtime error: shift exponent 64",
        })
        code, stdout, _ = self.run_main(junit)
        self.assertEqual(code, 1)
        self.assertIn("| Failed test | First sanitizer report |\n| - | - |\n"
                      "| `overread` | SUMMARY: AddressSanitizer: heap-buffer-overflow in A\\|B |\n"
                      "| `plain` |  |\n"
                      "| `ub` | /a.cpp:1:2: runtime error: shift exponent 64 |\n", stdout)

    def test_markdown_uses_ctest_messages_only_without_a_sanitizer_report(self):
        diagnostic = "SUMMARY: AddressSanitizer: sample"
        long_reason = "Failed <setup> | " + "x" * 300
        junit = self.write(suite(
            case("timeout", "fail", '<failure message="Timeout"/>'),
            case("abort", "fail", '<failure message="Subprocess aborted"/>'),
            case("error", "fail", f'<error message="{html.escape(long_reason)}"/>'),
            case("sanitizer", "fail", f'<failure message="Failed"/><system-out>{diagnostic}</system-out>'),
            case("missing", "fail", '<failure message=" "/><system-out>Unrelated output</system-out>'),
        ))
        summary = self.write("", "summary.md")
        code, stdout, stderr = self.run_main(junit, "--json", "--summary", summary)
        self.assertEqual((code, stderr), (1, ""))
        data = json.loads(stdout)
        self.assertEqual({test["name"]: test["report"] for test in data["tests"]},
                         {"abort": None, "error": None, "missing": None, "sanitizer": diagnostic, "timeout": None})
        markdown = summary.read_text(encoding="utf-8")
        self.assertIn("| Failed test | First sanitizer report or CTest failure |", markdown)
        self.assertIn("| `timeout` | Timeout |", markdown)
        self.assertIn("| `abort` | Subprocess aborted |", markdown)
        excerpt = "Failed &lt;setup&gt; \\| " + "x" * (197 - len("Failed <setup> | ")) + "..."
        self.assertIn(f"| `error` | {excerpt} |", markdown)
        self.assertIn("| `missing` |  |", markdown)
        self.assertIn(f"| `sanitizer` | {diagnostic} |", markdown)

    def test_reports_include_junit_failure_and_error_diagnostics(self):
        summary = "SUMMARY: AddressSanitizer: example"
        for tag in ("failure", "error"):
            for element in (f'<{tag} message="{summary}"/>', f"<{tag}>{summary}</{tag}>"):
                with self.subTest(element=element):
                    junit = self.write(suite(case("unit", "fail", element)))
                    code, stdout, _ = self.run_main(junit, "--json")
                    self.assertEqual(code, 1)
                    self.assertEqual(json.loads(stdout)["tests"][0]["report"], summary)

    def test_failed_tests_without_reports_keep_the_single_column_table(self):
        code, stdout, _ = self.run_main(self.write(suite(case("plain", "fail", '<failure message=""/><system-out>FAIL</system-out>'))))
        self.assertEqual(code, 1)
        self.assertIn("| Failed test |\n| - |\n| `plain` |\n", stdout)

    def test_table_details_preserve_html_text_and_backslashes_before_pipes(self):
        text, failing = sanitizer_report.summarize(
            "ASan", {"unexpected": "failed", "known": "failed"},
            {"known": r"guest<arg>\|host & fallback"},
            {"unexpected": r"stack<Foo>\|Bar & Baz"},
        )
        self.assertTrue(failing)
        self.assertIn(r"| `unexpected` | stack&lt;Foo&gt;&#92;\|Bar &amp; Baz |", text)
        self.assertIn(r"| `known` | guest&lt;arg&gt;&#92;\|host &amp; fallback |", text)

    def test_cell_collapses_whitespace_and_escapes_pipes(self):
        self.assertEqual(sanitizer_report.cell("  foo \n  bar | baz  "), r"foo bar \| baz")
        self.assertEqual(sanitizer_report.cell("plain text"), "plain text")
        self.assertEqual(sanitizer_report.cell("a | b | c"), r"a \| b \| c")

    def test_detail_cell_escapes_html_and_consecutive_pipe_backslashes(self):
        self.assertEqual(sanitizer_report.detail_cell('  <foo> & "bar" | baz  '), '&lt;foo&gt; &amp; "bar" \\| baz')
        self.assertEqual(sanitizer_report.detail_cell(r"foo \| bar"), r"foo &#92;\| bar")
        self.assertEqual(sanitizer_report.detail_cell(r"foo \\| bar"), r"foo &#92;&#92;\| bar")
        self.assertEqual(sanitizer_report.detail_cell(r"C:\dir\file.cpp:10"), r"C:\dir\file.cpp:10")

    def test_names_remain_literal_in_every_summary_table(self):
        names = ("one|two", "`fence`", "line\nnext\rreturn", "carriage\rreturn", "\\|<script>&中文*_")
        for name in names:
            for details, known, outcome in (({}, {}, "failed"), ({name: "report"}, {}, "failed"),
                                            ({}, {name: "reason"}, "failed"), ({}, {name: "reason"}, "passed"),
                                            ({}, {name: "reason"}, None)):
                with self.subTest(name=name, outcome=outcome, details=bool(details)):
                    found = {name: outcome} if outcome else {"ordinary": "passed"}
                    text, failing = sanitizer_report.summarize("ASan", found, known, details)
                    rows = [line for line in text.splitlines() if line.startswith("| <code>")]
                    self.assertEqual(len(rows), 1)
                    self.assertEqual(rows[0].count("|"), 3 if known and outcome or details else 2)
                    encoded = rows[0].split("<code>", 1)[1].split("</code>", 1)[0]
                    self.assertEqual(html.unescape(encoded), name.replace("\r", r"\r").replace("\n", r"\n"))
                    self.assertRegex(encoded, r"\A(?:[^\W_]| |&#\d+;)*\Z")
                    self.assertEqual(failing, outcome == "failed" and not known)

    def test_cli_json_keeps_original_names_and_appends_literal_markdown(self):
        names = ("one|two", "`fence`", "line\nnext\rreturn", "carriage\rreturn", "\\|<script>&中文*_")
        path = self.write(suite(*(case(html.escape(name, quote=True).replace("\r", "&#13;").replace("\n", "&#10;"),
                                      "disabled", '<skipped/><failure/><system-out>ERROR: AddressSanitizer: bad access</system-out>')
                                  for name in names)))
        before = path.read_bytes()
        summary = self.write("existing\n", "summary.md")
        completed = subprocess.run([sys.executable, str(Path(sanitizer_report.__file__)), str(path),
                                    "--json", "--summary", str(summary)],
                                   capture_output=True, encoding="utf-8", timeout=15)
        self.assertEqual(completed.returncode, 1, completed.stderr)
        self.assertEqual(completed.stderr, "")
        data = json.loads(completed.stdout)
        self.assertTrue(data["unexpected_failure"])
        self.assertEqual([test["name"] for test in data["tests"]], sorted(names))
        self.assertEqual([(test["outcome"], test["unexpected"], test["report"]) for test in data["tests"]],
                         [("failed", True, "ERROR: AddressSanitizer: bad access")] * len(names))
        markdown = summary.read_text(encoding="utf-8")
        self.assertTrue(markdown.startswith("existing\n"))
        self.assertIn("5 tests: 0 passed, 0 skipped, 5 failed.", markdown)
        rows = [line for line in markdown.splitlines() if line.startswith("| <code>")]
        self.assertEqual(len(rows), len(names))
        for row, name in zip(rows, sorted(names)):
            self.assertEqual(row.count("|"), 3)
            encoded = row.split("<code>", 1)[1].split("</code>", 1)[0]
            self.assertEqual(html.unescape(encoded), name.replace("\r", r"\r").replace("\n", r"\n"))
        self.assertEqual(path.read_bytes(), before)

    def test_explicit_failures_override_skipped_and_disabled_statuses(self):
        for status in ("run", "notrun", "disabled", None):
            for failure in ("failure", "error"):
                for skip in ("", '<skipped/>', '<skipped message="SKIP_RETURN_CODE=77"/>'):
                    with self.subTest(status=status, failure=failure, skip=skip):
                        path = self.write(suite(case("contradiction", status, skip + f"<{failure}/>")))
                        self.assertEqual(sanitizer_report.results(path), {"contradiction": "failed"})
                        self.assertEqual(self.run_main(path)[0], 1)
                        known = self.write_known("contradiction address tracked issue")
                        code, stdout, _ = self.run_main(path, "--known", known, "--sanitizer", "address")
                        self.assertEqual(code, 0)
                        self.assertIn("1 failed (1 known)", stdout)

    def test_closed_output_keeps_the_exit_status_without_a_traceback(self):
        junit = self.write(suite(case("passing"), case("failing", "fail", '<failure message="Failed"/>')))
        script = Path(sanitizer_report.__file__).resolve()
        read_fd, write_fd = os.pipe()
        os.close(read_fd)
        try:
            process = subprocess.Popen([sys.executable, str(script), str(junit), "--json"],
                                       stdout=write_fd, stderr=subprocess.PIPE)
        finally:
            os.close(write_fd)
        try:
            _, stderr = process.communicate(timeout=30)
        except subprocess.TimeoutExpired:
            process.kill()
            process.communicate()
            raise
        self.assertEqual(stderr.decode("utf-8", errors="replace"), "")
        self.assertEqual(process.returncode, 1)


class RepositoryKnownFailuresTests(unittest.TestCase):
    def test_every_entry_parses(self):
        self.assertIsInstance(sanitizer_report.load_known(KNOWN_FAILURES, list(sanitizer_report.SANITIZERS)), dict)

    def test_entries_stay_sorted_by_test_name(self):
        names = [line.split(None, 1)[0] for line in KNOWN_FAILURES.read_text(encoding="utf-8").splitlines() if line.strip()]
        self.assertEqual(names, sorted(names))



class SummaryInputAliasTests(unittest.TestCase):
    def check_aliases(self, kind):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for target in ("junit", "known"):
                with self.subTest(target=target):
                    source = root / "input.xml"
                    known = root / "known.txt"
                    source.write_text(suite(case("unit")), encoding="utf-8")
                    known.write_text("unit address a known failure\n", encoding="utf-8")
                    original = {path: path.read_bytes() for path in (source, known)}
                    selected = source if target == "junit" else known
                    alias = root / "summary"
                    if kind == "direct":
                        alias = selected
                    elif kind == "hardlink":
                        os.link(selected, alias)
                    else:
                        try:
                            alias.symlink_to(selected)
                        except OSError as error:
                            if getattr(error, "winerror", None) == 1314:
                                self.skipTest("needs symbolic-link creation privilege")
                            raise
                    completed = subprocess.run([sys.executable, str(Path(sanitizer_report.__file__)), str(source),
                                                "--known", str(known), "--sanitizer", "address", "--summary", str(alias)],
                                               capture_output=True)
                    self.assertEqual(completed.returncode, 2, completed.stderr)
                    self.assertEqual(completed.stdout, b"")
                    self.assertIn(b"summary output must differ from input", completed.stderr)
                    self.assertNotIn(b"Traceback", completed.stderr)
                    self.assertEqual({path: path.read_bytes() for path in original}, original)
                    if kind != "direct":
                        alias.unlink()

    def test_direct_input_aliases_are_rejected(self):
        self.check_aliases("direct")

    def test_hardlink_input_aliases_are_rejected(self):
        self.check_aliases("hardlink")

    def test_symlink_input_aliases_are_rejected(self):
        self.check_aliases("symlink")

    def test_separate_summary_still_appends(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / "input.xml"
            source.write_text(suite(case("unit")), encoding="utf-8")
            output = root / "summary"
            output.write_bytes(b"existing\n")
            completed = subprocess.run([sys.executable, str(Path(sanitizer_report.__file__)), str(source), "--summary", str(output)], capture_output=True)
            self.assertEqual(completed.returncode, 0, completed.stderr)
            self.assertEqual(output.read_bytes(), b"existing\n" + completed.stdout)
            self.assertEqual(source.read_text(), suite(case("unit")))


class CellTextTests(unittest.TestCase):
    def test_cell_collapses_whitespace_and_escapes_pipes(self):
        self.assertEqual(sanitizer_report.cell(' a  b|c '), 'a b\\|c')
        self.assertEqual(sanitizer_report.detail_cell('x|y'), 'x\\|y')

    def test_test_name_uses_backticks_unless_the_name_has_pipes_or_breaks(self):
        self.assertEqual(sanitizer_report.test_name('ok'), '`ok`')
        self.assertEqual(sanitizer_report.test_name('a|b'), '<code>a&#124;b</code>')


if __name__ == "__main__":
    unittest.main()
