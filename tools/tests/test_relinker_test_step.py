import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

WORKFLOW = Path(__file__).resolve().parents[2] / ".github/workflows/build.yml"

RETRIED_LOG = """ 1/11 Test  #1: fails_then_passes .................***Failed    0.08 sec
 2/11 Test  #2: segfaults_then_passes .............***Exception: SegFault  0.02 sec
 3/11 Test  #3: aborts_on_linux_then_passes .......Subprocess aborted***Exception:   0.02 sec
 4/11 Test  #4: aborts_on_windows_then_passes .....Exit code 0xc0000409***Exception:   0.25 sec
 5/11 Test  #5: times_out_then_passes .............***Timeout   2.94 sec
 6/11 Test  #6: always_fails ......................***Failed    0.01 sec
 7/11 Test  #7: always_passes .....................   Passed    0.13 sec
 8/11 Test  #8: aborts_twice_then_passes ..........Subprocess aborted***Exception:   0.02 sec
 9/11 Test  #9: spaced name fails then passes .....Subprocess aborted***Exception:   0.02 sec
10/11 Test #10: spaced name always fails ..........***Failed    0.01 sec
11/11 Test #11: spaced name always passes .........   Passed    0.01 sec
      Test  #1: fails_then_passes .................   Passed    0.06 sec
      Test  #2: segfaults_then_passes .............   Passed    0.10 sec
      Test  #3: aborts_on_linux_then_passes .......   Passed    0.00 sec
      Test  #4: aborts_on_windows_then_passes .....   Passed    0.02 sec
      Test  #5: times_out_then_passes .............   Passed    0.02 sec
      Test  #6: always_fails ......................***Failed    0.01 sec
      Test  #8: aborts_twice_then_passes ..........Exit code 0xc0000409***Exception:   0.25 sec
      Test  #8: aborts_twice_then_passes ..........   Passed    0.01 sec
      Test  #9: spaced name fails then passes .....   Passed    0.01 sec
      Test #10: spaced name always fails ..........***Failed    0.01 sec
"""


class RelinkerTestStepTests(unittest.TestCase):
    def test_relinker_ctest_fails_when_no_test_is_registered(self):
        steps = [line for line in WORKFLOW.read_text(encoding="utf-8").splitlines()
                 if "ctest --test-dir build-relinker " in line]
        self.assertEqual(len(steps), 1)
        self.assertIn("--no-tests=error", steps[0])

    def test_relinker_failed_tests_are_retried(self):
        text = WORKFLOW.read_text(encoding="utf-8")
        steps = [line for line in text.splitlines() if "ctest --test-dir build-relinker " in line]
        self.assertEqual(len(steps), 1)
        self.assertIn('--repeat "$repeat"', steps[0])
        job = text[text.index("\n  relinker:\n"):text.index("\n  relinker-asan:\n")]
        self.assertIn("repeat=until-pass:2", job)
        self.assertIn('if [ "$RUNNER_OS" = Windows ]; then repeat=until-pass:3; fi', job)

    def test_relinker_job_reports_tests_slower_than_30_seconds(self):
        text = WORKFLOW.read_text(encoding="utf-8")
        steps = [line for line in text.splitlines() if "ctest --test-dir build-relinker " in line]
        self.assertIn("--output-log ctest.log", steps[0])
        job = text[text.index("\n  relinker:\n"):text.index("\n  relinker-asan:\n")]
        self.assertIn("- name: Report slow and flaky tests", job)
        self.assertLess(job.index("ctest --test-dir build-relinker "), job.index("- name: Report slow and flaky tests"))
        report = job[job.index("- name: Report slow and flaky tests"):]
        self.assertIn("if: ${{ !cancelled() }}", report)
        self.assertIn("[ -f ctest.log ] || exit 0", report)
        self.assertIn("max[name] > 30", report)
        self.assertIn("title=Flaky test::", report)
        self.assertIn("' ctest.log", report)

    @unittest.skipUnless(shutil.which("awk"), "needs awk")
    def test_flaky_report_names_each_test_that_passed_on_a_retry(self):
        reports = [line.strip() for line in WORKFLOW.read_text(encoding="utf-8").splitlines() if "title=Flaky test::" in line]
        self.assertEqual(len(reports), 2)
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory) / "ctest.log"
            log.write_text(RETRIED_LOG, encoding="utf-8")
            for report in reports:
                self.assertTrue(report.startswith("awk '"))
                program = report[len("awk '"):report.index("'", len("awk '"))]
                output = subprocess.run(["awk", program, log.name], cwd=directory,
                                        env=dict(os.environ, RUNNER_OS="Linux"), capture_output=True, text=True, check=True).stdout
                self.assertEqual(re.findall(r"^::warning title=Flaky test::(.+) failed and then passed on a retry on Linux;", output, re.M), [
                    "fails_then_passes", "segfaults_then_passes", "aborts_on_linux_then_passes", "aborts_on_windows_then_passes",
                    "times_out_then_passes", "aborts_twice_then_passes", "spaced name fails then passes"])


if __name__ == "__main__":
    unittest.main()
