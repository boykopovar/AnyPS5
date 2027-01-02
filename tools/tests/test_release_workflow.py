import shlex
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

WORKFLOW = Path(__file__).resolve().parents[2] / ".github/workflows/release.yml"


def publish_job():
    return WORKFLOW.read_text(encoding="utf-8").split("\n  publish:\n", 1)[1]


class ReleaseWorkflowTests(unittest.TestCase):
    def test_release_jobs_do_not_use_caches(self):
        workflow = WORKFLOW.read_text(encoding="utf-8")
        self.assertIn("cache-mode: none", workflow.splitlines())
        self.assertEqual(workflow.count("cache-mode:"), 1)
        self.assertNotIn("ccache", workflow.lower())
        self.assertNotIn("actions/cache", workflow.lower())


class PublishJobTests(unittest.TestCase):
    def test_checkout_keeps_no_credentials(self):
        job = publish_job()
        checkout = job.split("      - uses: actions/checkout@v7", 1)[1].split("      - uses:", 1)[0]
        self.assertIn("persist-credentials: false", checkout)

    def test_write_token_is_not_in_the_job_environment(self):
        job_environment = publish_job().split("    env:\n", 1)[1].split("    steps:", 1)[0]
        self.assertNotIn("GH_TOKEN", job_environment)


@unittest.skipUnless(shutil.which("bash"), "Bash is required for the release-step fixture")
class DraftReleaseStepTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        probe = subprocess.run([shutil.which("bash"), "-lc", "command -v python3"], capture_output=True, text=True)
        if probe.returncode:
            raise unittest.SkipTest("python3 is required by the release-step fixture")

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.dist = self.root / "dist"
        self.dist.mkdir()
        for name in ("alpha.zip", "beta.zip"):
            (self.dist / name).write_bytes(name.encode())
        self.runner_temp = self.root / "runner-temp"
        self.runner_temp.mkdir()
        step = publish_job().split("      - name: Create or refresh draft and upload files\n", 1)[1]
        step = step.split("      - name: Publish complete release\n", 1)[0]
        run = step.split("        run: |\n", 1)[1]
        self.script = self.root / "step.sh"
        self.script.write_text('source "$PWD/config.sh"\n' +
                               'gh() {\n'
                               '  printf \'%s\\n\' "$*" >> "$PWD/gh-calls.log"\n'
                               '  if [[ "$1 $2" == \'release list\' ]]; then\n'
                               '    if [[ "$GH_STATE" == missing ]]; then printf \'[]\\n\'; else printf \'[{"tagName":"%s","isDraft":%s}]\\n\' "$RELEASE_TAG" "$GH_IS_DRAFT"; fi\n'
                               '  elif [[ "$1 $2" == \'release view\' && "$*" == *\'--json body\'* ]]; then printf \'%s\' "$GH_BODY"\n'
                               '  elif [[ "$1 $2" == \'release view\' && "$*" == *\'--json assets\'* ]]; then printf \'%s\\n\' "$GH_ASSETS"\n'
                               '  elif [[ "$1 $2" == \'release create\' || "$1 $2" == \'release edit\' || "$1 $2" == \'release upload\' ]]; then return 0\n'
                               '  else printf \'unexpected gh call: %s\\n\' "$*" >&2; return 2; fi\n'
                               '}\npython() { python3 "$@"; }\n' +
                               "\n".join(line[10:] if line.startswith("          ") else line
                                         for line in run.splitlines()) + "\n", newline="\n")

    def run_step(self, state, assets, body="workflow marker", draft=True):
        calls = self.root / "gh-calls.log"
        calls.unlink(missing_ok=True)
        values = {
            "GH_STATE": state,
            "GH_IS_DRAFT": "true" if draft else "false",
            "GH_BODY": body,
            "GH_ASSETS": "\n".join(assets),
            "GH_CALL_LOG": "gh-calls.log",
            "RELEASE_TAG": "v1.2.3",
            "RELEASE_MARKER": "workflow marker",
            "RUNNER_TEMP": "runner-temp",
            "GITHUB_SHA": "abc123",
        }
        (self.root / "config.sh").write_text(
            "\n".join(f"export {name}={shlex.quote(value)}" for name, value in values.items()) + "\n",
            encoding="utf-8", newline="\n",
        )
        result = subprocess.run([shutil.which("bash"), self.script.name], cwd=self.root,
                                capture_output=True, text=True, timeout=30)
        return result, calls.read_text(encoding="utf-8").splitlines() if calls.exists() else []

    def test_matching_assets_pass_regardless_of_remote_order(self):
        result, calls = self.run_step("draft", ["beta.zip", "alpha.zip"])
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue(any(call.startswith("release upload ") for call in calls), calls)

    def test_missing_release_is_created_as_a_draft_before_asset_verification(self):
        result, calls = self.run_step("missing", ["beta.zip", "alpha.zip"])
        self.assertEqual(result.returncode, 0, result.stderr)
        create = next(index for index, call in enumerate(calls) if call.startswith("release create "))
        verify = next(index for index, call in enumerate(calls) if "--json assets" in call)
        self.assertIn("dist/alpha.zip", calls[create])
        self.assertIn("dist/beta.zip", calls[create])
        self.assertLess(create, verify)

    def test_missing_extra_and_duplicate_assets_fail_verification(self):
        for assets in (["alpha.zip"], ["alpha.zip", "beta.zip", "extra.zip"],
                       ["alpha.zip", "alpha.zip", "beta.zip"]):
            with self.subTest(assets=assets):
                result, calls = self.run_step("draft", assets)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("Draft release assets do not exactly match", result.stdout + result.stderr)
                self.assertTrue(any(call.startswith("release upload ") for call in calls), calls)

    def test_published_release_and_unowned_draft_stop_before_upload(self):
        for state, draft, body in (("published", False, "workflow marker"), ("draft", True, "other marker")):
            with self.subTest(state=state, body=body):
                result, calls = self.run_step(state, ["alpha.zip", "beta.zip"], body=body, draft=draft)
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse(any(call.startswith("release upload ") for call in calls), calls)

    def test_final_publish_step_follows_asset_verification(self):
        job = publish_job()
        verification = job.index('if ! diff -u "$RUNNER_TEMP/expected-release-assets"')
        publish = job.index("      - name: Publish complete release")
        self.assertLess(verification, publish)
        self.assertIn('run: gh release edit "$RELEASE_TAG" --draft=false', job[publish:])


if __name__ == "__main__":
    unittest.main()
