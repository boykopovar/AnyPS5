import re
import unittest
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[2]
WORKFLOWS = REPOSITORY / ".github/workflows"
STEP = re.compile(r"^      -\s+", re.M)
USES = re.compile(r"""uses["']?\s*:\s*["']?([^\s"'@,}]+)""")
CONDITION = re.compile(r"""(?:\A|^        )["']?if["']?[ \t]*:[ \t]*(.*?)\n(?=        [\w"'#]|\Z)""", re.M | re.S)
EVENT = "(github.event_name == 'push' || github.event_name == 'pull_request')"
GRAPH = "${{ !cancelled() && github.event_name == 'push' && hashFiles('test-graph.json') != '' }}"
SAVES = [
    f"runner.os == 'Windows' && steps.toolchain.outputs.cache-hit != 'true' && {EVENT}",
    GRAPH,
    f"steps.submodule-cache.outputs.cache-hit != 'true' && {EVENT}",
    f"steps.toolchain.outputs.cache-hit != 'true' && {EVENT}",
    f"steps.seed-cache.outputs.cache-hit != 'true' && {EVENT}",
    f"steps.ffmpeg-cache.outputs.cache-hit != 'true' && {EVENT}",
    GRAPH,
]
CCACHE_SAVE = "          save: ${{ github.ref == 'refs/heads/main' && github.event_name == 'push' }}"
ACTIONS = {"actions/cache/restore", "actions/cache/save", "actions/checkout", "actions/github-script",
           "actions/upload-artifact", "hendrikmuhs/ccache-action"}
CACHING = ["area-labels.yml", "build-manual.yml", "build.yml", "input-mapper.yml", "pages.yml", "pr-overlap.yml", "release.yml",
           "sanitizers.yml", "windows-msys2.yml"]
BUILD = ["name: Build", "on:", "permissions:", "concurrency:", "env:", "jobs:"]
MANUAL = ["name: Manual build", "on:", "permissions:", "jobs:"]
CALL = ["uses: ./.github/workflows/build.yml", "cache-mode: read", "permissions:", "with:"]


def top(text):
    return [line for line in text.splitlines() if line[:1].strip()]


def keys(text, block, indent):
    lines = text.split(f"\n{block}:\n", 1)[1].splitlines()
    lines = lines[:next((index for index, line in enumerate(lines) if line[:1].strip()), len(lines))]
    return [line[indent:] for line in lines if line.startswith(" " * indent) and line[indent:indent + 1].strip()]


class BuildCacheSaveTests(unittest.TestCase):
    def setUp(self):
        self.files = {path.name: path.read_text(encoding="utf-8") for path in sorted(WORKFLOWS.iterdir())}
        self.text = self.files["build.yml"]
        self.manual = self.files["build-manual.yml"]
        self.steps = STEP.split(self.text)[1:]

    def test_a_manual_run_starts_only_through_the_read_only_caller(self):
        self.assertEqual(top(self.text), BUILD)
        self.assertEqual(keys(self.text, "on", 2), ["push:", "pull_request:", "workflow_call:"])
        self.assertNotIn("cache-mode", self.text)
        self.assertEqual([name for name, text in self.files.items() if "build.yml" in text],
                         ["build-manual.yml", "build.yml"])
        self.assertEqual(top(self.manual), MANUAL)
        self.assertEqual(keys(self.manual, "jobs", 2), ["build:"])
        self.assertEqual(keys(self.manual, "jobs", 4), CALL)
        self.assertEqual(self.manual.count("cache-mode"), 1)

    def test_no_other_workflow_mentions_a_cache(self):
        self.assertEqual([name for name, text in self.files.items() if "cache" in text.lower()], CACHING)

    def test_build_uses_only_the_actions_checked_here(self):
        self.assertEqual(set(USES.findall(self.text)), ACTIONS)

    def test_a_cache_is_saved_only_by_push_and_pull_request_runs(self):
        saves = [step for step in self.steps if "actions/cache/save" in step]
        self.assertEqual([CONDITION.findall(step) for step in saves], [[condition] for condition in SAVES])
        self.assertEqual(self.text.count("actions/cache/save"), len(SAVES))

    def test_the_ccache_is_saved_only_by_push_builds_of_main(self):
        steps = [step for step in self.steps if "ccache-action" in step]
        self.assertEqual([[line for line in step.splitlines() if "save" in line] for step in steps], [[CCACHE_SAVE]])
        self.assertEqual(self.text.count("ccache-action"), 1)


if __name__ == "__main__":
    unittest.main()
