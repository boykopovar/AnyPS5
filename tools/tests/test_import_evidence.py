import contextlib
import io
import json
import os
import runpy
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import import_evidence as evidence


BASE, HEAD, OTHER = "a" * 40, "b" * 40, "c" * 40
START = "Start 73: guest_import_audit (run 1/2)"
END = "37/80 Test #73: guest_import_audit ...............   Passed    0.41 sec"
FAILED = "37/80 Test #73: guest_import_audit ...............***Failed    0.41 sec"
RETRY = "Test #73: guest_import_audit ...............   Passed    0.41 sec"


class ImportEvidenceTests(unittest.TestCase):
    def setUp(self):
        self.repo = {"full_name": "example/project", "id": 2}
        self.run = dict(id=14, name="Build", repository=self.repo, path=".github/workflows/build.yml", workflow_id=7,
                        event="pull_request", status="completed", conclusion="success", run_attempt=1,
                        head_repository={"id": 9, "owner": {"login": "fork"}}, head_branch="feature", head_sha=HEAD)
        self.pr = dict(number=4, state="open", changed_files=1, base={"ref": "main"},
                       head={"sha": HEAD, "ref": "feature", "repo": {"id": 9}})
        self.final = self.pr
        self.lookup = [self.pr]
        self.files = [dict(filename="core/relinker/cli/src/NativeModules.cpp", status="modified")]
        self.other = self.pr | {"number": 8, "state": "closed", "head": {"sha": OTHER}}
        self.other_files = [dict(filename="README.md", status="modified")]
        self.delivered = []
        self.fail_head = None
        self.lost_log = None
        self.arrivals = []
        self.gate = [f"PR #4 at {HEAD} merged into main at {BASE}"]
        self.jobs = []
        self.logs = {1: self.gate}
        for i, (name, label) in enumerate([("eligibility", "ubuntu-latest"),
                                           ("relinker (ubuntu-latest, g++)", "ubuntu-latest"),
                                           ("windows", "windows-latest"), ("linux", "linux")], 1):
            self.jobs.append(dict(name=name, id=i, labels=[label], conclusion="success" if i < 4 else "skipped",
                                  run_id=14, run_attempt=1, head_sha=HEAD,
                                  steps=[dict(name="Merge the pull request into main", conclusion="success")]))
            if i in (2, 3):
                self.logs[i] = [f"ref: {BASE}", BASE, "PR_NUMBER: 4", f"PR_HEAD: {HEAD}", START, END]

    def render(self, publish=True):
        writes = []
        reads = iter([self.pr, self.final])
        arrivals = iter(self.arrivals)
        self.checks = list(self.delivered)
        self.logs_read = []

        def api(path, *, data=None, pages=False):
            if path == "check-runs":
                if data["head_sha"] == self.fail_head:
                    raise subprocess.CalledProcessError(1, "gh")
                writes.append(data)
                for check in (*next(arrivals, ()), data):
                    self.checks.append(check | {"id": len(self.checks) + 1, "app": {"slug": "github-actions"}})
            elif path == "actions/workflows/build.yml":
                return {"id": 7}
            elif path == "actions/workflows/build-manual.yml":
                return {"id": 11}
            elif path == f"actions/runs/14/attempts/{self.run['run_attempt']}/jobs?per_page=100":
                return {"jobs": self.jobs, "total_count": len(self.jobs)}
            elif path == "pulls/4":
                return next(reads)
            elif path == "pulls?state=open&base=main&head=fork%3Afeature":
                return self.lookup
            elif path == f"compare/main...{HEAD}?per_page=1":
                return {"files": self.files}
            elif path == "pulls/8":
                return self.other
            elif path == f"compare/{BASE}...{HEAD}?per_page=1":
                return {"files": self.files}
            elif path == f"compare/{BASE}...{OTHER}?per_page=1":
                if self.other_files is None:
                    raise subprocess.CalledProcessError(1, "gh", stderr=b"HTTP 404")
                return {"files": self.other_files}
            elif path.startswith("commits/") and pages:
                return [{"check_runs": []}, {"check_runs": list(self.checks)}]
            elif path.endswith("/logs"):
                self.logs_read.append(int(path.split("/")[2]))
                if self.logs_read[-1] == self.lost_log:
                    raise subprocess.CalledProcessError(1, "gh", stderr=b"HTTP 404")
                return self.logs[int(path.split("/")[2])]
            else:
                self.fail(path)

        with patch.dict(os.environ, GITHUB_REPOSITORY="example/project"), patch.object(evidence, "api", api), \
                contextlib.redirect_stdout(io.StringIO()) as self.output:
            self.writes = writes
            evidence.report_imports(self.run, publish)
        self.assertTrue(all(write["status"] == "completed" for write in writes))
        return [w["output"] for w in writes]

    def assert_verdict(self, conclusion, title, index=0):
        write = self.writes[index]
        self.assertEqual((write["conclusion"], write["output"]["title"]), (conclusion, title))

    def test_exact_fork_head_and_skipped_full_job(self):
        self.assertEqual(self.render(False), [])
        result, = self.render()
        self.assertEqual(self.writes[0]["head_sha"], HEAD)
        self.assert_verdict("success", "Passed on Linux and Windows")
        self.assertEqual(result["summary"].count("guest_import_audit passed"), 2)
        self.assertIn("job skipped", result["summary"])

    def test_no_write_on_stale_input(self):
        for update in (dict(head_sha=OTHER), dict(workflow_id=42), dict(head_branch="other"),
                       dict(event="push"), dict(head_repository={"id": 8}), dict(name="Other")):
            with patch.dict(self.run, update):
                self.assertEqual(self.render(), [])
        self.final = self.pr | {"head": self.pr["head"] | {"sha": OTHER}}
        self.assertEqual(self.render(), [])

    def test_every_current_pull_request_gets_a_verdict(self):
        for path in ("core/relinker/codegen/src/x86/RedZoneFramer.cpp", "core/libs/nid/src/Sha1.cpp",
                     "tools/import_audit.py", "tools/nid_names.py"):
            self.files = [dict(filename=path, status="modified")]
            self.render()
            self.assert_verdict("success", "Passed on Linux and Windows")
        self.files = [dict(filename="core/libs/prx/libc/Export.cpp", status="modified")]
        self.render()
        self.assert_verdict("neutral", "Not applicable")
        self.assertEqual(self.logs_read, [1])
        self.files[0].update(status="renamed", previous_filename="tools/import_audit.py")
        self.render()
        self.assert_verdict("success", "Passed on Linux and Windows")
        self.pr["changed_files"] = 2
        self.render()
        self.assert_verdict("success", "Passed on Linux and Windows; review the warnings")

    def test_a_build_without_inputs_never_passes(self):
        for change in (dict(conclusion="failure"), dict(conclusion="cancelled")):
            with patch.dict(self.jobs[0], change):
                self.render()
                self.assert_verdict("action_required", "No result for Linux and Windows")
        self.lost_log = 1
        self.render()
        self.assert_verdict("action_required", "No result for Linux and Windows")
        self.lost_log = 2
        self.render()
        self.assert_verdict("action_required", "No result for Linux")
        self.lost_log = None
        self.jobs = []
        self.render()
        self.assert_verdict("action_required", "No result for Linux and Windows")
        self.files = [dict(filename="README.md", status="modified")]
        self.render()
        self.assert_verdict("neutral", "Not applicable")
        for lookup in ([], [self.pr | {"head": self.pr["head"] | {"sha": OTHER}}], [self.pr, self.pr]):
            self.lookup = lookup
            self.assertEqual(self.render(), [])

    def test_the_newest_conclusive_build_wins(self):
        def existing(conclusion, external_id, number=1):
            return dict(id=number, head_sha=HEAD, external_id=external_id, name=evidence.CHECK, status="completed",
                        conclusion=conclusion, app={"slug": "github-actions"})
        cases = (("failure", "4:15:1", END, 0), ("failure", "4:13:1", END, 1), ("success", "4:13:1", FAILED, 1),
                 ("success", "4:15:1", FAILED, 0), ("success", "4:13:1", None, 0), ("failure", "4:13:1", None, 0),
                 ("action_required", "4:15:1", END, 1), ("neutral", "4:14:1", END, 1), ("success", "4:14:1", END, 0),
                 ("failure", "8:15:1", END, 1), ("failure", None, END, 1))
        for conclusion, external_id, line, count in cases:
            with self.subTest(conclusion=conclusion, external_id=external_id, line=line):
                self.logs[2][5:] = [line] if line else []
                self.delivered = [existing(conclusion, external_id)]
                self.assertEqual(len(self.render()), count)
        self.delivered = [existing("failure", "4:15:1") | {"app": {"slug": "other"}}]
        self.logs[2][5:] = [END]
        self.assertEqual(len(self.render()), 1)
        self.logs[2][5:] = []
        self.delivered = [existing("neutral", "4:15:1")]
        self.assertEqual(self.render(), [])
        self.files = [dict(filename="README.md", status="modified")]
        self.delivered = [existing("neutral", "4:12:1"), existing("action_required", "4:13:1", 2)]
        self.render()
        self.assert_verdict("neutral", "Not applicable")
        self.delivered.append(existing("neutral", "4:13:2", 3))
        self.assertEqual(self.render(), [])

    def other_report(self, conclusion, external_id):
        return dict(name=evidence.CHECK, head_sha=HEAD, external_id=external_id, details_url="link", status="completed",
                    conclusion=conclusion, output=dict(title=external_id, summary="text"))

    def test_a_newer_report_that_lands_first_stays_last(self):
        for line, conclusion, external_id, restored in (
                (END, "failure", "4:15:1", True), (FAILED, "success", "4:15:1", True), (None, "failure", "4:13:1", True),
                (END, "failure", "4:13:1", False), (END, "action_required", "4:15:1", False), (END, "failure", "8:15:1", False)):
            with self.subTest(line=line, conclusion=conclusion, external_id=external_id):
                self.logs[2][5:] = [line] if line else []
                other = self.other_report(conclusion, external_id)
                self.arrivals = [[other]]
                self.render()
                self.assertEqual(self.writes[1:], [other] if restored else [])

    def test_a_report_that_lands_during_a_restore_stays_last(self):
        second, third = self.other_report("success", "4:15:1"), self.other_report("failure", "4:16:1")
        self.arrivals = [[second], [third]]
        self.render()
        self.assertEqual(self.writes[1:], [second, third])

    def test_a_rerun_finishes_an_interrupted_restore(self):
        for line, own, external_id in ((END, "success", "4:15:1"), (None, "action_required", "4:13:1")):
            with self.subTest(own=own):
                self.logs[2][5:] = [line] if line else []
                newest = self.other_report("failure", external_id)
                self.delivered = [check | {"id": i, "app": {"slug": "github-actions"}} for i, check in
                                  enumerate((newest, self.other_report(own, "4:14:1")), 1)]
                self.render()
                self.assertEqual(self.writes, [newest])
                self.delivered = self.checks
                self.assertEqual(self.render(), [])

    def test_a_partial_rerun_keeps_the_jobs_that_passed(self):
        self.run["run_attempt"] = 2
        for job in self.jobs:
            job["run_attempt"] = 2
        self.logs[2][5:] = [FAILED]
        self.delivered = [dict(id=1, head_sha=HEAD, external_id="4:14:1", name=evidence.CHECK, status="completed",
                               conclusion="success", app={"slug": "github-actions"})]
        self.render()
        self.assert_verdict("failure", "Failed on Linux")

    def test_retried_test(self):
        self.logs[2][5:] = [FAILED, START, RETRY]
        result, = self.render()
        self.assert_verdict("success", "Passed on Linux and Windows; review the warnings")
        self.assertIn("passed only after a retry on Linux", result["summary"])
        self.logs[2][7] = RETRY.replace("   Passed", "***Failed")
        self.render()
        self.assert_verdict("failure", "Failed on Linux")

    def dispatch(self):
        self.run.update(event="workflow_dispatch", head_sha=BASE, head_branch="main", head_repository=self.repo,
                        name="Manual build", path=".github/workflows/build-manual.yml", workflow_id=11)
        for job in self.jobs:
            job.update(head_sha=BASE, name="build / " + job["name"])
        self.gate.append(f"PR #8 at {OTHER} merged into main at {BASE}")
        for i in (2, 3):
            self.logs[i][2:4] = ["PR_NUMBER: 4 8", f"PR_HEAD: {HEAD} {OTHER}"]

    def test_dispatch_uses_the_nested_linux_job(self):
        self.dispatch()
        self.jobs[1]["conclusion"] = "skipped"
        self.jobs[3].update(name="build / linux / linux", conclusion="success")
        self.logs[4] = self.logs[2].copy()
        self.render()
        self.assert_verdict("success", "Passed on Linux and Windows")

    def test_dispatch_checks_the_ordered_batch(self):
        self.dispatch()
        result, = self.render()
        self.assertIn("Combined build", result["summary"])
        self.assert_verdict("success", "Passed on Linux and Windows")
        self.logs[2][2:4] = ["PR_NUMBER: 8 4", f"PR_HEAD: {OTHER} {HEAD}"]
        self.assertIn("checkout mismatch", self.render()[0]["summary"])
        self.gate.append(self.gate[0])
        self.assertEqual(self.render(), [])

    def test_a_manual_run_counts_only_from_the_manual_workflow(self):
        self.dispatch()
        for update in (dict(name="Build"), dict(path=".github/workflows/build.yml"), dict(workflow_id=7),
                       dict(event="pull_request")):
            with patch.dict(self.run, update):
                self.assertEqual(self.render(), [])
        with patch.dict(self.jobs[3], name="linux"):
            self.assertEqual(self.render(), [])
            self.assertEqual(self.output.getvalue(), "No check: the job name 'linux' does not start with 'build / '.\n")
        self.assertEqual(len(self.render()), 1)
        self.assertNotIn("No check", self.output.getvalue())

    def test_batch_wiring_on_a_non_target(self):
        self.dispatch()
        for state in ("closed", "open"):
            self.other["state"] = state
            self.other_files = [dict(filename="CMakeLists.txt", status="modified")]
            result = self.render()[0]
            self.assert_verdict("success", "Passed on Linux and Windows; review the warnings")
            self.assertIn("#8 · Review changes", result["summary"])
            self.assertEqual([w["conclusion"] for w in self.writes[1:]], ["neutral"] * (state == "open"))
        self.other["head"] = {"sha": "d" * 40}
        self.assertIn("#8 · Review changes", self.render()[0]["summary"])
        self.other_files = []
        self.assertIn("#8 · Incomplete file list", self.render()[0]["summary"])

    def test_batch_fixture_builder_on_a_non_target(self):
        self.dispatch()
        for path in ("core/relinker/relinker/tests/guest_import_fixtures.py",
                     "core/relinker/relinker/tests/test_guest_intel_trampolines.py",
                     "tools/tests/test_import_audit.py"):
            self.other_files = [dict(filename=path, status="modified")]
            result, = self.render()
            self.assert_verdict("success", "Passed on Linux and Windows; review the warnings")
            self.assertIn("#8 · Review changes", result["summary"])
            self.assertEqual(self.writes[0]["head_sha"], HEAD)

    def test_missing_comparison_warns_remaining_targets(self):
        self.dispatch()
        self.other_files = None
        with self.assertRaisesRegex(RuntimeError, "PRs: 8"):
            self.render()
        delivered, = self.writes
        self.assertEqual(delivered["conclusion"], "success")
        self.assertIn("review the warnings", delivered["output"]["title"])
        self.assertIn("#8 · Could not verify", delivered["output"]["summary"])

    def test_compare_file_limit(self):
        self.files *= 300
        self.pr["changed_files"] = len(self.files)
        self.assertIn("Incomplete file list", self.render()[0]["summary"])
        self.assert_verdict("success", "Passed on Linux and Windows; review the warnings")

    def test_partial_delivery_resumes_per_head_and_attempt(self):
        self.dispatch()
        self.other["state"] = "open"
        self.other_files = self.files
        self.fail_head = HEAD
        with self.assertRaisesRegex(RuntimeError, "PRs: 4"):
            self.render()
        delivered, = self.writes
        self.assertEqual(delivered["head_sha"], OTHER)
        self.fail_head = None
        self.delivered = [delivered | {"id": 1, "app": {"slug": "github-actions"}}]
        self.render()
        self.assertEqual([w["head_sha"] for w in self.writes], [HEAD])
        self.delivered[0]["external_id"] = "8:13:1"
        self.assertEqual(len(self.render()), 2)

    def test_only_the_named_test_decides(self):
        self.run["conclusion"] = "failure"
        with patch.dict(self.jobs[1], conclusion="failure"):
            result, = self.render()
            self.assert_verdict("success", "Passed on Linux and Windows")
            self.assertIn("job failure · guest_import_audit passed", result["summary"])
        for change in (dict(conclusion="cancelled"), dict(conclusion="skipped"), dict(labels=["wrong"]), dict(steps=[])):
            with patch.dict(self.jobs[1], change):
                self.render()
                self.assert_verdict("action_required", "No result for Linux")
        for line in (END.replace("Passed", "***Skipped"), END.replace("#73", "#72")):
            self.logs[2][5:] = [line]
            self.render()
            self.assert_verdict("action_required", "No result for Linux")
        self.logs[2][5:] = [END.replace("Passed", "***Failed")]
        self.render()
        self.assert_verdict("failure", "Failed on Linux")
        self.logs[3][5:] = []
        self.render()
        self.assert_verdict("failure", "Failed on Linux")
        self.logs[2] = self.logs[2][:-2]
        self.assertIn("not observed", self.render()[0]["summary"])
        self.assert_verdict("action_required", "No result for Linux and Windows")

    def test_two_jobs_on_one_platform(self):
        self.jobs[3]["conclusion"] = "success"
        self.logs[4] = self.logs[2][:4]
        self.render()
        self.assert_verdict("success", "Passed on Linux and Windows")
        self.logs[4] = self.logs[2][:4] + [START, END.replace("Passed", "***Failed")]
        self.render()
        self.assert_verdict("failure", "Failed on Linux")

    def test_a_passing_rerun_counts(self):
        self.run["run_attempt"] = 2
        for job in self.jobs:
            job["run_attempt"] = 2
        self.render()
        self.assert_verdict("success", "Passed on Linux and Windows")

    def test_changed_wiring_or_untrusted_job(self):
        self.pr["changed_files"] = 2
        self.files.append(dict(filename=".github/workflows/build.yml", status="modified"))
        self.assertIn("Review changes", self.render()[0]["summary"])
        self.assert_verdict("success", "Passed on Linux and Windows; review the warnings")
        for change in (dict(run_attempt=2), dict(run_id=15), dict(head_sha=OTHER)):
            with patch.dict(self.jobs[1], change):
                self.assertEqual(self.render(), [])

    @patch.dict(os.environ, GITHUB_REPOSITORY="example/project")
    def test_log_cli_versions(self):
        raw = f"\x1b[36;1mcommand\x1b[0m\n{START}\n{END}".encode()
        unsupported = subprocess.CalledProcessError(1, "gh", stderr=b"unknown flag: --allow-escape-sequences")
        with patch.object(subprocess, "check_output", side_effect=[raw, unsupported, raw]) as command:
            for _ in range(2):
                self.assertEqual(evidence.audit_result(evidence.api("actions/jobs/2/logs")), "passed")
            self.assertIn("--allow-escape-sequences", command.call_args_list[0].args[0])
            self.assertNotIn("--allow-escape-sequences", command.call_args.args[0])

    def test_preview_rejects_a_value_that_is_not_a_run_id(self):
        for value in ("", "0", "-1", "1x", "\u0661", "https://github.com/example/project/actions/runs/14"):
            with patch.object(evidence, "api") as api, self.assertRaisesRegex(SystemExit, "Pass a Build run ID"):
                evidence.preview(value)
            api.assert_not_called()

    def test_preview_repository(self):
        for environment, repository in (({}, "boykopovar/AnyPS5"),
                                        ({"GITHUB_REPOSITORY": "example/project"}, "example/project")):
            completed = subprocess.CompletedProcess([], 0, stdout=b'{"id": 14}')
            with patch.dict(os.environ), patch.object(subprocess, "run", return_value=completed) as command, \
                    patch.object(evidence, "report_imports") as report:
                os.environ.pop("GITHUB_REPOSITORY", None)
                os.environ.update(environment)
                evidence.preview("14")
            self.assertEqual(command.call_args.args[0], ["gh", "api", f"repos/{repository}/actions/runs/14"])
            report.assert_called_once_with({"id": 14}, False)

    def test_workflow_run_event_requests_utf8_explicitly(self):
        event = {"workflow_run": {"id": 14, "run_attempt": 1}}
        build = subprocess.CompletedProcess([], 0, stdout=b'{"id": 14, "run_attempt": 2}')
        with tempfile.TemporaryDirectory() as directory:
            event_path = Path(directory) / "event.json"
            with patch.dict(os.environ, GITHUB_EVENT_NAME="workflow_run", GITHUB_EVENT_PATH=str(event_path),
                            GITHUB_REPOSITORY="example/project"), \
                    patch.object(sys, "argv", [evidence.__file__]), \
                    patch.object(Path, "read_text", autospec=True, return_value=json.dumps(event)) as read_text, \
                    patch.object(subprocess, "run", return_value=build) as command:
                runpy.run_path(evidence.__file__, run_name="__main__")
        read_text.assert_called_once_with(event_path, encoding="utf-8")
        command.assert_called_once()

    def test_workflow_run_event_decodes_non_ascii_branch_without_utf8_mode(self):
        env = {**os.environ, "PYTHONUTF8": "0", "PYTHONCOERCECLOCALE": "0"}
        probe = subprocess.run([sys.executable, "-I", "-X", "utf8=0", "-c",
                                "import locale; print(locale.getpreferredencoding(False))"],
                               env=env, capture_output=True, timeout=10)
        if probe.stdout.decode("ascii", "replace").strip().lower().replace("-", "") == "utf8":
            self.skipTest("needs a non-UTF-8 host locale")
        with tempfile.TemporaryDirectory() as directory:
            event = Path(directory) / "event.json"
            event.write_bytes(json.dumps({"action": "completed", "workflow_run": {
                "id": 14, "run_attempt": 1, "head_branch": "fix/修-🐍😀"}}, ensure_ascii=False).encode("utf-8"))
            driver = "\n".join([
                "import runpy, subprocess, sys",
                "original_run = subprocess.run",
                "def fake_run(command, **options):",
                "    if command[0] != 'gh':",
                "        return original_run(command, **options)",
                "    print('API ' + command[2], flush=True)",
                "    return subprocess.CompletedProcess(command, 0, stdout=b'{\"id\": 14, \"run_attempt\": 2}', stderr=b'')",
                "subprocess.run = fake_run",
                "runpy.run_path(sys.argv[1], run_name='__main__')",
            ])
            result = subprocess.run([sys.executable, "-I", "-X", "utf8=0", "-c", driver, evidence.__file__, str(event)],
                                    env=env | {"GITHUB_EVENT_NAME": "workflow_run", "GITHUB_EVENT_PATH": str(event),
                                               "GITHUB_REPOSITORY": "example/project"},
                                    capture_output=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stderr.decode("utf-8", "replace"))
        self.assertEqual(result.stdout.decode("utf-8").strip(), "API repos/example/project/actions/runs/14")

    def test_preview_reports_errors_without_a_traceback(self):
        for error, message in ((subprocess.CalledProcessError(1, "gh", stderr=b"gh: Not Found (HTTP 404)\n"),
                                "gh: Not Found (HTTP 404)"),
                               (subprocess.TimeoutExpired("gh", 60), "Command 'gh' timed out after 60 seconds"),
                               (FileNotFoundError("gh is missing"), "gh is missing"),
                               (RuntimeError("Could not process PRs: 8"), "Could not process PRs: 8")):
            with patch.dict(os.environ), patch.object(evidence, "api", side_effect=error), \
                    self.assertRaises(SystemExit) as stopped:
                evidence.preview("14")
            self.assertEqual(stopped.exception.code, message)

    def test_ctest_boundaries(self):
        crashed = FAILED.replace("***Failed", "***Exception: SegFault")
        aborted = FAILED.replace("***Failed", "Exit code 0xc0000409***Exception:")
        killed = FAILED.replace("***Failed", "Subprocess aborted***Exception:")
        for lines, result in (([START, END], "passed"), ([END, START], "incomplete result"),
                              ([START, FAILED], "failed"), ([START, crashed], "failed"), ([START, aborted], "failed"),
                              ([START, killed, START, RETRY], "passed after a retry"), ([START, killed], "failed"),
                              ([START, FAILED.replace("***Failed", "***Timeout")], "failed"),
                              ([START, FAILED.replace("***Failed", "***Skipped")], "skipped"),
                              ([START, FAILED, START, RETRY], "passed after a retry"),
                              ([START, FAILED, START, RETRY.replace("   Passed", "***Failed")], "failed"),
                              ([START, END, START, RETRY], "repeated test"), ([START, FAILED, START], "incomplete result"),
                              ([START, END.replace("#73", "#72")], "incomplete result"),
                              ([END.replace("_audit", "_audit_extended")], "not observed")):
            self.assertEqual(evidence.audit_result(lines), result)


if __name__ == "__main__":
    unittest.main()
