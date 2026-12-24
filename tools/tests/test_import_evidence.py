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
END = "37/80 Test #73: guest_import_audit ........ Passed 0.41 sec"


class ImportEvidenceTests(unittest.TestCase):
    def setUp(self):
        self.repo = {"full_name": "example/project", "id": 2}
        self.run = dict(id=14, name="Build", repository=self.repo, path=".github/workflows/build.yml", workflow_id=7,
                        event="pull_request", status="completed", conclusion="success", run_attempt=1,
                        head_repository={"id": 9}, head_branch="feature", head_sha=HEAD)
        self.pr = dict(number=4, state="open", changed_files=1, base={"ref": "main"},
                       head={"sha": HEAD, "ref": "feature", "repo": {"id": 9}})
        self.final = self.pr
        self.files = [dict(filename="core/relinker/cli/src/NativeModules.cpp", status="modified")]
        self.other = self.pr | {"number": 8, "state": "closed", "head": {"sha": OTHER}}
        self.other_files = [dict(filename="README.md", status="modified")]
        self.delivered = []
        self.fail_head = None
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

        def api(path, *, data=None, pages=False):
            if path == "check-runs":
                if data["head_sha"] == self.fail_head:
                    raise subprocess.CalledProcessError(1, "gh")
                writes.append(data)
            elif path == "actions/workflows/build.yml":
                return {"id": 7}
            elif path == "actions/runs/14/attempts/1/jobs?per_page=100":
                return {"jobs": self.jobs, "total_count": len(self.jobs)}
            elif path == "pulls/4":
                return next(reads)
            elif path == "pulls/8":
                return self.other
            elif path == f"compare/{BASE}...{HEAD}?per_page=1":
                return {"files": self.files}
            elif path == f"compare/{BASE}...{OTHER}?per_page=1":
                if self.other_files is None:
                    raise subprocess.CalledProcessError(1, "gh", stderr=b"HTTP 404")
                return {"files": self.other_files}
            elif path.startswith("commits/") and pages:
                return [{"check_runs": []}, {"check_runs": self.delivered}]
            elif path.endswith("/logs"):
                return self.logs[int(path.split("/")[2])]
            else:
                self.fail(path)

        with patch.dict(os.environ, GITHUB_REPOSITORY="example/project"), patch.object(evidence, "api", api), \
                contextlib.redirect_stdout(io.StringIO()):
            self.writes = writes
            evidence.report_imports(self.run, publish)
        for write in writes:
            self.assertEqual((write["conclusion"], write["status"]), ("neutral", "completed"))
        return [w["output"] for w in writes]

    def test_exact_fork_head_and_skipped_full_job(self):
        self.assertEqual(self.render(False), [])
        result, = self.render()
        self.assertEqual(self.writes[0]["head_sha"], HEAD)
        self.assertEqual(result["title"], "Both platforms observed")
        self.assertEqual(result["summary"].count("guest_import_audit passed"), 2)
        self.assertIn("job skipped", result["summary"])

    def test_no_write_on_stale_or_unrelated_input(self):
        for update in (dict(head_sha=OTHER), dict(workflow_id=42), dict(head_branch="other"),
                       dict(event="push"), dict(head_repository={"id": 8}), dict(name="Other")):
            with patch.dict(self.run, update):
                self.assertEqual(self.render(), [])
        self.final = self.pr | {"head": self.pr["head"] | {"sha": OTHER}}
        self.assertEqual(self.render(), [])
        self.final = self.pr
        self.files = [dict(filename="core/relinker/codegen/src/x86/RedZoneFramer.cpp", status="modified")]
        self.assertEqual(self.render(), [])
        self.files[0].update(status="renamed", previous_filename="tools/import_audit.py")
        self.assertEqual(len(self.render()), 1)
        self.pr["changed_files"] = 2
        self.assertEqual(self.render()[0]["title"], "Review needed")

    def dispatch(self):
        self.run.update(event="workflow_dispatch", head_sha=BASE, head_branch="main", head_repository=self.repo)
        for job in self.jobs:
            job["head_sha"] = BASE
        self.gate.append(f"PR #8 at {OTHER} merged into main at {BASE}")
        for i in (2, 3):
            self.logs[i][2:4] = ["PR_NUMBER: 4 8", f"PR_HEAD: {HEAD} {OTHER}"]

    def test_dispatch_checks_the_ordered_batch(self):
        self.dispatch()
        result, = self.render()
        self.assertIn("Combined build", result["summary"])
        self.assertEqual(result["title"], "Both platforms observed")
        self.logs[2][2:4] = ["PR_NUMBER: 8 4", f"PR_HEAD: {OTHER} {HEAD}"]
        self.assertIn("checkout mismatch", self.render()[0]["summary"])
        self.gate.append(self.gate[0])
        self.assertEqual(self.render(), [])

    def test_batch_wiring_on_a_non_target(self):
        self.dispatch()
        self.other_files = [dict(filename="core/relinker/CMakeLists.txt", status="modified")]
        for state in ("closed", "open"):
            self.other["state"] = state
            result, = self.render()
            self.assertEqual(result["title"], "Review needed")
            self.assertIn("#8 · Review changes", result["summary"])
            self.assertEqual(self.writes[0]["head_sha"], HEAD)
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
            self.assertEqual(result["title"], "Review needed")
            self.assertIn("#8 · Review changes", result["summary"])
            self.assertEqual(self.writes[0]["head_sha"], HEAD)
        self.files = self.other_files
        self.assertEqual(self.render(), [])

    def test_missing_comparison_warns_remaining_targets(self):
        self.dispatch()
        self.other_files = None
        with self.assertRaisesRegex(RuntimeError, "PRs: 8"):
            self.render()
        delivered, = self.writes
        self.assertEqual(delivered["output"]["title"], "Review needed")
        self.assertIn("#8 · Could not verify", delivered["output"]["summary"])

    def test_compare_file_limit(self):
        self.files *= 300
        self.pr["changed_files"] = len(self.files)
        self.assertEqual(self.render()[0]["title"], "Review needed")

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
        self.delivered = [delivered | {"app": {"slug": "github-actions"}}]
        self.render()
        self.assertEqual([w["head_sha"] for w in self.writes], [HEAD])
        self.delivered[0]["external_id"] = "8:14:2"
        self.assertEqual(len(self.render()), 2)

    def test_no_clean_pair_for_a_failed_job_or_missing_test(self):
        for change in (dict(conclusion="failure"), dict(conclusion="cancelled"), dict(conclusion="skipped"),
                       dict(labels=["wrong"]), dict(steps=[])):
            with patch.dict(self.jobs[1], change):
                result, = self.render()
                self.assertEqual(result["title"], "Review needed")
                if change.get("conclusion") == "failure":
                    self.assertIn("job failure · guest_import_audit passed", result["summary"])
        self.logs[2] = self.logs[2][:-2]
        self.assertIn("not observed", self.render()[0]["summary"])
        self.assertEqual(self.render()[0]["title"], "Review needed")

    def test_changed_wiring_or_untrusted_job(self):
        self.pr["changed_files"] = 2
        self.files.append(dict(filename=".github/workflows/build.yml", status="modified"))
        self.assertIn("Review changes", self.render()[0]["summary"])
        self.assertEqual(self.render()[0]["title"], "Review needed")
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
        failed = END.replace("Passed", "***Failed")
        for lines, result in (([START, END], "passed"), ([END, START], "incomplete result"),
                              ([START, failed], "failed"), ([START, END.replace("Passed", "***Skipped")], "skipped"),
                              ([START, failed, START, END], "retry or repeated test"),
                              ([START, END.replace("#73", "#72")], "incomplete result"),
                              ([END.replace("_audit", "_audit_extended")], "not observed")):
            self.assertEqual(evidence.audit_result(lines), result)


if __name__ == "__main__":
    unittest.main()
