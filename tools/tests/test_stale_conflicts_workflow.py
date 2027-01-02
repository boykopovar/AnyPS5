import json
import os
import shutil
import subprocess
import tempfile
import textwrap
import unittest
from pathlib import Path

WORKFLOW = Path(__file__).resolve().parents[2] / ".github/workflows/stale-conflicts.yml"
CONFLICT_WORKFLOW = Path(__file__).resolve().parents[2] / ".github/workflows/conflict-label.yml"
PR_CONFLICT_WORKFLOW = Path(__file__).resolve().parents[2] / ".github/workflows/conflict-label-pr.yml"


class StaleLabelStepTests(unittest.TestCase):
    def test_label_cleanup_step_runs_with_pipefail(self):
        text = WORKFLOW.read_text(encoding="utf-8")
        step = text.split("      - env:", 1)[1].split("      - uses:", 1)[0]
        self.assertIn("gh pr list", step)
        self.assertIn("shell: bash", step)


def concurrency_of(path):
    lines = path.read_text(encoding="utf-8").splitlines()
    start = lines.index("concurrency:")
    found = {}
    for line in lines[start + 1:]:
        if line.strip() and not line.startswith(" "):
            break
        if ":" in line:
            key, value = line.strip().split(":", 1)
            found[key.strip()] = value.strip()
    return found


class ConflictLabelConcurrencyTests(unittest.TestCase):
    def test_a_scan_in_flight_is_never_cancelled_by_the_next_trigger(self):
        self.assertEqual(
            concurrency_of(CONFLICT_WORKFLOW),
            {"group": "conflict-label", "cancel-in-progress": "false"},
            "a cancel-in-progress value that is true for a push or the hourly schedule "
            "kills every scan of the open pull requests before it finishes",
        )

    def test_only_the_hourly_schedule_and_a_manual_run_still_scan(self):
        text = CONFLICT_WORKFLOW.read_text(encoding="utf-8")
        triggers = text.split("\non:\n", 1)[1].split("\npermissions:", 1)[0]
        self.assertIn("  schedule:\n    - cron: '0 * * * *'", triggers)
        self.assertIn("  workflow_dispatch:", triggers)
        self.assertNotIn("push:", triggers, "a run created by a push to main replaces the pending one "
                         "within seconds, and the runner queue waits longer than main goes between pushes")
        self.assertNotIn("pull_request", triggers, "each pull request event would start a scan of every open pull request")


class ConflictLabelPullRequestTests(unittest.TestCase):
    def run_label_step(self, states, delete_fails=False):
        text = PR_CONFLICT_WORKFLOW.read_text(encoding="utf-8")
        script = textwrap.dedent(text.split("        run: |\n", 1)[1]).rstrip() + "\n"
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            gh = root / "gh"
            gh.write_text(textwrap.dedent("""\
                #!/usr/bin/env python3
                import json
                import os
                import sys
                from pathlib import Path

                args = sys.argv[1:]
                log = Path(os.environ["GH_TEST_LOG"])
                calls = json.loads(log.read_text()) if log.exists() else []
                calls.append(args)
                log.write_text(json.dumps(calls))
                if "-X" in args:
                    raise SystemExit(1 if os.environ.get("GH_TEST_DELETE_FAIL") == "1" else 0)
                if len(args) > 1 and "/pulls/" in args[1]:
                    index = sum(1 for call in calls[:-1] if len(call) > 1 and "/pulls/" in call[1])
                    states = json.loads(os.environ["GH_TEST_STATES"])
                    state = states[min(index, len(states) - 1)]
                    query = args[args.index("--jq") + 1]
                    print(state.split()[-1] if query.startswith("any(") else state)
            """), encoding="utf-8")
            sleep = root / "sleep"
            sleep.write_text(textwrap.dedent("""\
                #!/usr/bin/env python3
                import os
                import sys
                from pathlib import Path

                with Path(os.environ["GH_TEST_SLEEP_LOG"]).open("a") as log:
                    log.write(" ".join(sys.argv[1:]) + "\\n")
            """), encoding="utf-8")
            gh.chmod(0o755)
            sleep.chmod(0o755)
            step = root / "step.sh"
            step.write_text(script, encoding="utf-8")
            env = os.environ.copy()
            env.update({
                "PATH": str(root) + os.pathsep + env.get("PATH", ""),
                "GH_REPO": "owner/repo",
                "PR": "42",
                "GH_TEST_LOG": str(root / "calls.json"),
                "GH_TEST_SLEEP_LOG": str(root / "sleeps.log"),
                "GH_TEST_STATES": json.dumps(states),
                "GH_TEST_DELETE_FAIL": "1" if delete_fails else "0",
            })
            result = subprocess.run(["bash", "-e", "-o", "pipefail", str(step)], cwd=root, env=env,
                                    capture_output=True, text=True, timeout=10)
            calls = json.loads((root / "calls.json").read_text())
            sleeps = (root / "sleeps.log").read_text().splitlines() if (root / "sleeps.log").exists() else []
            return result, calls, sleeps

    def test_a_newer_push_replaces_only_the_check_of_the_same_pull_request(self):
        self.assertEqual(
            concurrency_of(PR_CONFLICT_WORKFLOW),
            {"group": "conflict-label-pr-${{ github.event.pull_request.number }}", "cancel-in-progress": "true"},
        )

    @unittest.skipUnless(os.name != "nt" and shutil.which("bash"), "runs the workflow's Bash step locally")
    def test_unknown_then_unlabeled_conflict_adds_the_label_once(self):
        result, calls, sleeps = self.run_label_step(["null false", "false false"])
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(sum("/pulls/42" in call[1] for call in calls), 2)
        self.assertEqual(sum("/issues/42/labels" in call[1] and "DELETE" not in call for call in calls), 1)
        self.assertEqual(sleeps, ["15"])

    @unittest.skipUnless(os.name != "nt" and shutil.which("bash"), "runs the workflow's Bash step locally")
    def test_merged_conflict_with_label_deletes_it_once(self):
        result, calls, _ = self.run_label_step(["true true"])
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(sum("/pulls/42" in call[1] for call in calls), 1)
        self.assertEqual(sum("DELETE" in call for call in calls), 1)

    @unittest.skipUnless(os.name != "nt" and shutil.which("bash"), "runs the workflow's Bash step locally")
    def test_failed_delete_succeeds_only_when_the_followup_read_confirms_removal(self):
        result, calls, _ = self.run_label_step(["true true", "false"], delete_fails=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(sum("DELETE" in call for call in calls), 1)
        self.assertEqual(sum("/pulls/42" in call[1] for call in calls), 2)

        result, calls, _ = self.run_label_step(["true true", "true"], delete_fails=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(sum("DELETE" in call for call in calls), 1)
        self.assertEqual(sum("/pulls/42" in call[1] for call in calls), 2)

    @unittest.skipUnless(os.name != "nt" and shutil.which("bash"), "runs the workflow's Bash step locally")
    def test_twenty_unknown_mergeability_responses_do_not_write_labels(self):
        result, calls, _ = self.run_label_step(["null false"] * 20)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(sum("/pulls/42" in call[1] for call in calls), 20)
        self.assertFalse(any("/issues/42/labels" in call[1] for call in calls))

    def test_the_check_runs_no_pull_request_code(self):
        text = PR_CONFLICT_WORKFLOW.read_text(encoding="utf-8")
        triggers = text.split("\non:\n", 1)[1].split("\npermissions:", 1)[0]
        self.assertEqual(triggers.strip(), "pull_request_target:\n    types: [synchronize, reopened]")
        self.assertIn("\npermissions: {}\n", text)
        self.assertEqual(text.count("permissions:"), 2)
        self.assertIn("    permissions:\n      pull-requests: write\n    steps:", text)
        self.assertNotIn("uses:", text)
        self.assertNotIn("github.event.pull_request.head", text)


if __name__ == "__main__":
    unittest.main()
