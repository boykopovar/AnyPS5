import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

BODY = (
    "### What\nFix x.\n\n### Tested\nNot tested.\n\n### Checklist\n"
    "- [x] Depends on: none\n- [x] AI-assisted: no\n"
)


class BodyBomTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(directory.cleanup)
        cls.template = Path(directory.name)

        def git(*args):
            return subprocess.run(
                ["git", "-c", "user.name=Conventions Test", "-c", "user.email=test@example.com",
                 "-c", "commit.gpgsign=false", "-c", "maintenance.auto=false", *args],
                cwd=cls.template, capture_output=True, text=True, check=True,
            )

        git("init", "-q")
        (cls.template / "README.md").write_text("# Example\n", encoding="utf-8")
        git("add", ".")
        git("commit", "-qm", "docs: add readme")

    def run_checker(self, body, arguments=None, event=None):
        checker = Path(__file__).resolve().parents[1] / "check_conventions.py"
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            shutil.copytree(self.template, root, dirs_exist_ok=True)
            (root / "body.md").write_bytes(body)
            if event is not None:
                (root / "event.json").write_bytes(event)
            return subprocess.run(
                [sys.executable, "-I", str(checker), "--base", "HEAD", "--head", "HEAD",
                 *(arguments or ["--title", "fix: x", "--body", "body.md"])],
                cwd=root, capture_output=True, text=True, encoding="utf-8",
                env={key: value for key, value in os.environ.items()
                     if key not in ("GITHUB_EVENT_PATH", "GITHUB_STEP_SUMMARY", "GITHUB_ACTIONS")},
            )

    def test_body_with_utf8_bom_keeps_its_first_section(self):
        result = self.run_checker(b"\xef\xbb\xbf" + BODY.encode("utf-8"))
        self.assertNotIn("section 'What' is missing", result.stdout)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_body_without_bom_passes(self):
        result = self.run_checker(BODY.encode("utf-8"))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def assertUsageError(self, result, option):
        self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
        self.assertIn(f"error: {option} ", result.stderr)
        self.assertNotIn("Traceback", result.stderr)
        self.assertEqual(result.stdout, "")

    def test_missing_body_is_a_usage_error(self):
        result = self.run_checker(BODY.encode("utf-8"), ["--title", "fix: x", "--body", "absent.md"])
        self.assertUsageError(result, "--body")

    def test_body_that_is_not_utf8_is_a_usage_error(self):
        result = self.run_checker(b"\xff\xfe" + BODY.encode("utf-8"))
        self.assertUsageError(result, "--body")

    def test_missing_event_is_a_usage_error(self):
        result = self.run_checker(BODY.encode("utf-8"), ["--event", "absent.json"])
        self.assertUsageError(result, "--event")

    def test_malformed_event_is_a_usage_error(self):
        result = self.run_checker(BODY.encode("utf-8"), ["--event", "event.json"], b"{")
        self.assertUsageError(result, "--event")

    def test_event_that_is_not_an_object_is_a_usage_error(self):
        result = self.run_checker(BODY.encode("utf-8"), ["--event", "event.json"], b"[]")
        self.assertUsageError(result, "--event")

    def test_excessively_nested_event_is_a_usage_error(self):
        depth = sys.getrecursionlimit() + 64
        probe = "import json, sys\ntry:\n    json.loads(sys.stdin.read())\nexcept RecursionError:\n    sys.exit(3)\n"
        for _ in range(8):
            if subprocess.run([sys.executable, "-c", probe], input="[" * depth + "]" * depth, text=True,
                              encoding="utf-8", capture_output=True).returncode == 3:
                break
            depth *= 2
        else:
            self.fail("JSON decoder accepted every bounded nesting probe")
        nested = ("[" * (depth + 128) + "]" * (depth + 128)).encode("utf-8")
        result = self.run_checker(BODY.encode("utf-8"), ["--event", "event.json"], nested)
        self.assertUsageError(result, "--event")
        self.assertNotIn("not a JSON object", result.stderr)

    def test_event_pull_request_without_a_title_or_body_is_a_usage_error(self):
        for pull_request in ({"body": BODY}, {"title": "fix: x"}, {"title": None, "body": BODY}, {"title": "fix: x", "body": 1}, "fix: x", [1], None, {}, "", []):
            with self.subTest(pull_request=pull_request):
                event = json.dumps({"pull_request": pull_request}).encode("utf-8")
                result = self.run_checker(b"", ["--event", "event.json"], event)
                self.assertUsageError(result, "--event")

    def test_event_pull_request_with_a_null_body_is_checked(self):
        event = json.dumps({"pull_request": {"title": "fix: x", "body": None}}).encode("utf-8")
        result = self.run_checker(b"", ["--event", "event.json"], event)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("[pr-template]", result.stdout)
        self.assertNotIn("Traceback", result.stderr)

    def test_event_pull_request_body_is_checked(self):
        event = json.dumps({"pull_request": {"title": "fix: x", "body": BODY}}).encode("utf-8")
        result = self.run_checker(b"", ["--event", "event.json"], event)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_event_pull_request_body_with_a_bom_keeps_its_first_section(self):
        event = json.dumps({"pull_request": {"title": "fix: x", "body": "\ufeff" + BODY}}).encode("utf-8")
        result = self.run_checker(b"", ["--event", "event.json"], event)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
