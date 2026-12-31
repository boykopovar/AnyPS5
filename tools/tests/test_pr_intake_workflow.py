import json
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

WORKFLOW = Path(__file__).resolve().parents[2] / ".github/workflows/pr-intake.yml"

HARNESS = r"""
const fs = require('fs');
const script = fs.readFileSync(process.argv[2], 'utf8');
const AsyncFunction = Object.getPrototypeOf(async () => {}).constructor;
const run = new AsyncFunction('github', 'context', 'core', script);

async function one(scenario) {
  const calls = [];
  const rest = {
    pulls: {
      get: async () => {
        if (scenario.getError) {
          const error = new Error('Service Unavailable');
          error.status = scenario.getError;
          error.request = { method: 'GET', url: 'https://api.github.com/repos/boykopovar/AnyPS5/pulls/14000' };
          error.response = { status: scenario.getError, data: { message: 'Service Unavailable' } };
          throw error;
        }
        return { data: { state: 'open', base: { ref: 'main' }, user: { login: 'author' } } };
      },
      list: async () => [],
      update: async () => { calls.push('close'); return { data: {} }; },
    },
    repos: {
      getCollaboratorPermissionLevel: async () => {
        if (scenario.permissionError) throw new Error('forbidden');
        return { data: { role_name: scenario.permission } };
      },
    },
    search: {
      issuesAndPullRequests: async () => ({ data: scenario.searchResponse ?? { total_count: scenario.merged, incomplete_results: false } }),
    },
    issues: {
      removeLabel: async () => {
        calls.push('removeLabel');
        if (scenario.removeError) {
          const error = new Error('label');
          error.status = scenario.removeError;
          throw error;
        }
        return { data: {} };
      },
      getLabel: async () => ({ data: {} }),
      createLabel: async () => ({ data: {} }),
      addLabels: async () => { calls.push('addLabels'); return { data: [] }; },
      listComments: async () => ({ data: [] }),
      createComment: async () => { calls.push('createComment'); return { data: {} }; },
    },
  };
  const others = scenario.pullList ?? Array.from({ length: scenario.others }, (_, index) => ({ number: 90 + index, user: { login: 'author' } }));
  const github = {
    rest,
    paginate: async (method) => {
      if (method === rest.pulls.list) { calls.push('listOpenPRs'); return others; }
      if (method === rest.issues.listComments) return [];
      throw new Error('unexpected paginate target');
    },
  };
  const core = { warning: () => calls.push('warning') };
  const context = {
    repo: { owner: 'boykopovar', repo: 'AnyPS5' },
    payload: { action: scenario.action, sender: { login: 'contributor' }, pull_request: { number: 14000 } },
  };
  try {
    await run(github, context, core);
  } catch (error) {
    calls.push('THREW:' + error.message);
  }
  return { name: scenario.name, calls };
}

let input = '';
process.stdin.on('data', (chunk) => { input += chunk; });
process.stdin.on('end', async () => {
  const results = [];
  for (const scenario of JSON.parse(input)) {
    results.push(await one(scenario));
  }
  process.stdout.write(JSON.stringify(results));
});
"""

SCENARIOS = [
    {"name": "reopened by a maintainer", "action": "reopened", "permission": "write", "merged": 0, "others": 0,
     "label_removed": True, "closed": False, "warned": False},
    {"name": "reopened inside the limit with one merged", "action": "reopened", "permission": "read", "merged": 1,
     "others": 0, "label_removed": True, "closed": False, "warned": False},
    {"name": "reopened inside the limit with 25 merged", "action": "reopened", "permission": "read", "merged": 25,
     "others": 0, "label_removed": True, "closed": False, "warned": False},
    {"name": "reopened over the limit", "action": "reopened", "permission": "read", "merged": 0, "others": 1,
     "label_removed": False, "closed": True, "warned": False},
    {"name": "opened ignores a newer same-author PR", "action": "opened", "permission": "read", "merged": 0,
     "pullList": [{"number": 14001, "user": {"login": "author"}}],
     "label_removed": False, "closed": False, "warned": False},
    {"name": "reopened counts a newer same-author PR", "action": "reopened", "permission": "read", "merged": 0,
     "pullList": [{"number": 14001, "user": {"login": "author"}}],
     "label_removed": False, "closed": True, "warned": False},
    {"name": "19 distinct older PRs plus duplicate rows and other authors stay within 20", "action": "reopened",
     "permission": "read", "merged": 1,
     "pullList": ([{"number": 13980 + index, "user": {"login": "author"}} for index in range(19)] +
                  [{"number": 13980, "user": {"login": "author"}},
                   {"number": 13999, "user": {"login": "other"}}]),
     "label_removed": True, "closed": False, "warned": False},
    {"name": "20 distinct older PRs exceed the 20 limit", "action": "reopened", "permission": "read", "merged": 1,
     "pullList": [{"number": 13980 + index, "user": {"login": "author"}} for index in range(20)],
     "label_removed": False, "closed": True, "warned": False},
    {"name": "opened inside the limit", "action": "opened", "permission": "read", "merged": 0, "others": 0,
     "label_removed": False, "closed": False, "warned": False},
    {"name": "reopened when the permission check fails", "action": "reopened", "permissionError": True,
     "merged": 0, "others": 0, "label_removed": True, "closed": False, "warned": True},
    {"name": "reopened when the label is already gone", "action": "reopened", "permission": "read", "merged": 1,
     "others": 0, "removeError": 404, "label_removed": True, "closed": False, "warned": False},
    {"name": "reopened when label removal fails", "action": "reopened", "permission": "read", "merged": 1,
     "others": 0, "removeError": 500, "label_removed": True, "closed": False, "warned": True},
    {"name": "persistent API failure reports a machine-readable code", "action": "opened", "permission": "read",
     "merged": 0, "others": 0, "getError": 503, "label_removed": False, "closed": False, "warned": False,
     "failure": "PR_INTAKE_API_HTTP_503"},
    {"name": "incomplete merged count", "action": "opened", "permission": "read", "merged": 0,
     "searchResponse": {"total_count": 0, "incomplete_results": True},
     "label_removed": False, "closed": False, "warned": False, "failure": "Could not reliably count merged pull requests"},
    {"name": "missing merged count", "action": "opened", "permission": "read", "merged": 0,
     "searchResponse": {"incomplete_results": False},
     "label_removed": False, "closed": False, "warned": False, "failure": "Could not reliably count merged pull requests"},
    {"name": "negative merged count", "action": "opened", "permission": "read", "merged": 0,
     "searchResponse": {"total_count": -1, "incomplete_results": False},
     "label_removed": False, "closed": False, "warned": False, "failure": "Could not reliably count merged pull requests"},
    {"name": "fractional merged count", "action": "opened", "permission": "read", "merged": 0,
     "searchResponse": {"total_count": 1.5, "incomplete_results": False},
     "label_removed": False, "closed": False, "warned": False, "failure": "Could not reliably count merged pull requests"},
    {"name": "unsafe merged count", "action": "opened", "permission": "read", "merged": 0,
     "searchResponse": {"total_count": 9007199254740992, "incomplete_results": False},
     "label_removed": False, "closed": False, "warned": False, "failure": "Could not reliably count merged pull requests"},
    {"name": "complete zero merged count uses the open PR list", "action": "opened", "permission": "read",
     "merged": 0, "others": 0, "label_removed": False, "closed": False, "warned": False},
    {"name": "complete count at 20 skips the open PR list", "action": "opened", "permission": "read",
     "merged": 20, "others": 0, "label_removed": False, "closed": False, "warned": False},
]


def intake_script():
    lines = WORKFLOW.read_text(encoding="utf-8").splitlines()
    start = next(index for index, line in enumerate(lines) if line.strip() == "script: |") + 1
    indent = len(lines[start]) - len(lines[start].lstrip())
    script = []
    for line in lines[start:]:
        if line.strip() and len(line) - len(line.lstrip()) < indent:
            break
        script.append(line[indent:])
    return "\n".join(script)


class PrIntakeReopenTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.node = shutil.which("node")
        if not cls.node:
            raise unittest.SkipTest("the intake script runs in node")
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        root = Path(cls.temp.name)
        (root / "harness.js").write_text(HARNESS, encoding="utf-8")
        (root / "intake.js").write_text(intake_script(), encoding="utf-8")
        result = subprocess.run(
            [cls.node, "harness.js", "intake.js"], cwd=root, input=json.dumps(SCENARIOS), text=True,
            encoding="utf-8", capture_output=True, timeout=60, check=True,
        )
        cls.results = {item["name"]: item["calls"] for item in json.loads(result.stdout)}

    def test_label_close_and_warning_effects_match_each_scenario(self):
        for scenario in SCENARIOS:
            with self.subTest(scenario=scenario["name"]):
                calls = self.results[scenario["name"]]
                thrown = [call for call in calls if call.startswith("THREW")]
                if "failure" in scenario:
                    self.assertTrue(any(scenario["failure"] in call for call in thrown), calls)
                else:
                    self.assertFalse(thrown, calls)
                self.assertEqual("removeLabel" in calls, scenario["label_removed"], calls)
                self.assertEqual("close" in calls, scenario["closed"], calls)
                self.assertEqual("addLabels" in calls, scenario["closed"], calls)
                self.assertEqual("warning" in calls, scenario["warned"], calls)

    def test_persistent_api_failure_names_the_status_request_and_reason(self):
        calls = self.results["persistent API failure reports a machine-readable code"]
        thrown = [call for call in calls if call.startswith("THREW:")]
        self.assertEqual(len(thrown), 1, calls)
        message = thrown[0].removeprefix("THREW:")
        self.assertIn("PR_INTAKE_API_HTTP_503:", message)
        self.assertIn("GET https://api.github.com/repos/boykopovar/AnyPS5/pulls/14000", message)
        self.assertIn("Service Unavailable", message)

    def test_invalid_merged_counts_fail_before_listing_or_mutating(self):
        invalid = [scenario for scenario in SCENARIOS if scenario.get("searchResponse")]
        for scenario in invalid:
            with self.subTest(scenario=scenario["name"]):
                calls = self.results[scenario["name"]]
                self.assertTrue(any("Could not reliably count merged pull requests" in call for call in calls), calls)
                self.assertNotIn("listOpenPRs", calls)
                self.assertFalse(any(call in calls for call in ("removeLabel", "addLabels", "createComment", "close")), calls)

    def test_complete_zero_and_twenty_counts_keep_their_existing_paths(self):
        zero = self.results["complete zero merged count uses the open PR list"]
        twenty = self.results["complete count at 20 skips the open PR list"]
        self.assertIn("listOpenPRs", zero)
        self.assertNotIn("listOpenPRs", twenty)
        for calls in (zero, twenty):
            self.assertFalse(any(call in calls for call in ("addLabels", "createComment", "close")), calls)


if __name__ == "__main__":
    unittest.main()
