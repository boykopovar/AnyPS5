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
        return {
          data: {
            state: 'open',
            base: { ref: 'main' },
            user: { login: scenario.pr_author || 'author' },
            draft: scenario.pr_draft ?? false,
            labels: (scenario.pr_labels || []).map((label) => typeof label === 'string' ? { name: label } : label),
            author_association: scenario.pr_author_association || 'CONTRIBUTOR'
          }
        };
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
      issuesAndPullRequests: async () => ({ data: { total_count: scenario.merged, incomplete_results: false } }),
    },
    issues: {
      removeLabel: async (params) => {
        calls.push(`removeLabel:${params.name}`);
        if (scenario.removeError) {
          const error = new Error('label');
          error.status = scenario.removeError;
          throw error;
        }
        return { data: {} };
      },
      getLabel: async () => ({ data: {} }),
      createLabel: async () => ({ data: {} }),
      addLabels: async (params) => { calls.push(`addLabels:${params.labels.join(',')}`); return { data: [] }; },
      listComments: async () => ({ data: [] }),
      createComment: async () => { calls.push('createComment'); return { data: {} }; },
    },
  };
  const others = [];
  for (let i = 0; i < (scenario.others || 0); i++) {
    const isDraft = scenario.other_drafts && scenario.other_drafts[i] === true;
    const hasReviewQueue = scenario.other_review_queue && scenario.other_review_queue[i] === true;
    const labels = hasReviewQueue ? [{ name: 'review queue' }] : [];
    others.push({ number: 90 + i, user: { login: scenario.pr_author || 'author' }, draft: isDraft, labels });
  }
  const github = {
    rest,
    paginate: async (method) => {
      if (method === rest.pulls.list) return others;
      if (method === rest.issues.listComments) return [];
      throw new Error('unexpected paginate target');
    },
  };
  const core = { warning: () => calls.push('warning') };
  const context = {
    repo: { owner: 'boykopovar', repo: 'AnyPS5' },
    payload: {
      action: scenario.action,
      sender: { login: scenario.sender_login || 'contributor' },
      pull_request: { number: 14000 }
    },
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

BOTH = ["open PR limit", "WIP limit"]
OPEN_ONLY = ["open PR limit"]

SCENARIOS = [
    {"name": "reopened by a maintainer", "action": "reopened", "permission": "write", "merged": 0, "others": 0,
     "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "reopened inside the limit with one merged", "action": "reopened", "permission": "read", "merged": 1, "others": 0,
     "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "reopened inside the limit with 25 merged", "action": "reopened", "permission": "read", "merged": 25, "others": 0,
     "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "reopened over the limit", "action": "reopened", "permission": "read", "merged": 0, "others": 1,
     "expect_removed": [], "closed": True, "warned": False},
    {"name": "opened inside the limit", "action": "opened", "permission": "read", "merged": 0, "others": 0,
     "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "reopened when the permission check fails", "action": "reopened", "permissionError": True,
     "merged": 0, "others": 0, "expect_removed": BOTH, "closed": False, "warned": True},
    {"name": "reopened when the label is already gone", "action": "reopened", "permission": "read", "merged": 1, "others": 0,
     "removeError": 404, "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "reopened when label removal fails", "action": "reopened", "permission": "read", "merged": 1, "others": 0,
     "removeError": 500, "expect_removed": BOTH, "closed": False, "warned": True},
    {"name": "persistent API failure reports a machine-readable code", "action": "opened", "permission": "read",
     "merged": 0, "others": 0, "getError": 503, "expect_removed": [], "closed": False, "warned": False,
     "failure": "PR_INTAKE_API_HTTP_503"},

    {"name": "reopened by a maintainer (admin permission)", "action": "reopened", "permission": "admin", "merged": 0, "others": 0,
     "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "reopened by a maintainer (maintain permission)", "action": "reopened", "permission": "maintain", "merged": 0, "others": 0,
     "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "reopened by bot (author_association BOT)", "action": "reopened", "permission": "read", "merged": 0, "others": 0,
     "pr_author_association": "BOT", "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "reopened by bot (login ends with [bot])", "action": "reopened", "permission": "read", "merged": 0, "others": 0,
     "sender_login": "dependabot[bot]", "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "ready_for_review by maintainer", "action": "ready_for_review", "permission": "write", "merged": 25, "others": 15,
     "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "opened by a maintainer (write permission)", "action": "opened", "permission": "write", "merged": 0, "others": 3,
     "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "opened over the open PR limit as a maintainer is exempt", "action": "opened", "permission": "write", "merged": 0, "others": 5,
     "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "opened over the WIP cap as a maintainer is exempt", "action": "opened", "permission": "write", "merged": 30, "others": 15,
     "expect_removed": BOTH, "closed": False, "warned": False},

    {"name": "reopened inside the limit with 0 merged", "action": "reopened", "permission": "read", "merged": 0, "others": 0,
     "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "reopened inside the limit with 19 merged", "action": "reopened", "permission": "read", "merged": 19, "others": 0,
     "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "opened inside the limit with 5 merged", "action": "opened", "permission": "read", "merged": 5, "others": 0,
     "expect_removed": BOTH, "closed": False, "warned": False},

    {"name": "ready_for_review at cap (9 other active + trigger)", "action": "ready_for_review", "permission": "read", "merged": 25,
     "others": 9, "other_drafts": [False] * 9, "other_review_queue": [False] * 9,
     "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "ready_for_review under cap (8 active)", "action": "ready_for_review", "permission": "read", "merged": 30,
     "others": 8, "other_drafts": [False] * 8, "other_review_queue": [False] * 8,
     "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "ready_for_review over cap (10 other active + trigger)", "action": "ready_for_review", "permission": "read", "merged": 30,
     "others": 10, "other_drafts": [False] * 10, "other_review_queue": [False] * 10,
     "expect_removed": OPEN_ONLY, "closed": False, "warned": False, "adds_wip_limit": True},
    {"name": "ready_for_review with 9 active + 5 drafts -> allowed", "action": "ready_for_review", "permission": "read", "merged": 25,
     "others": 14, "other_drafts": [False] * 9 + [True] * 5, "other_review_queue": [False] * 14,
     "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "ready_for_review with 9 active + 3 in review queue -> allowed", "action": "ready_for_review", "permission": "read", "merged": 25,
     "others": 12, "other_drafts": [False] * 12, "other_review_queue": [False] * 9 + [True] * 3,
     "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "ready_for_review mixed active/review/draft -> allowed", "action": "ready_for_review", "permission": "read", "merged": 40,
     "others": 15, "other_drafts": [False] * 8 + [False] * 3 + [True] * 4,
     "other_review_queue": [False] * 8 + [True] * 3 + [False] * 4,
     "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "opened over cap (10 other active + trigger)", "action": "opened", "permission": "read", "merged": 25,
     "others": 10, "other_drafts": [False] * 10, "other_review_queue": [False] * 10,
     "expect_removed": OPEN_ONLY, "closed": False, "warned": False, "adds_wip_limit": True},
    {"name": "reopened over cap (10 other active + trigger)", "action": "reopened", "permission": "read", "merged": 30,
     "others": 10, "other_drafts": [False] * 10, "other_review_queue": [False] * 10,
     "expect_removed": OPEN_ONLY, "closed": False, "warned": False, "adds_wip_limit": True},
    {"name": "reopened at cap (9 other active + trigger)", "action": "reopened", "permission": "read", "merged": 25,
     "others": 9, "other_drafts": [False] * 9, "other_review_queue": [False] * 9,
     "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "ready_for_review already has WIP limit label", "action": "ready_for_review", "permission": "read", "merged": 25,
     "others": 10, "other_drafts": [False] * 10, "other_review_queue": [False] * 10,
     "pr_labels": ["WIP limit"], "expect_removed": OPEN_ONLY, "closed": False, "warned": False, "adds_wip_limit": True},
    {"name": "opened draft over cap is not counted", "action": "opened", "permission": "read", "merged": 25,
     "pr_draft": True, "others": 10, "other_drafts": [False] * 10, "other_review_queue": [False] * 10,
     "expect_removed": BOTH, "closed": False, "warned": False},
    {"name": "opened with review queue label over cap is not counted", "action": "opened", "permission": "read", "merged": 25,
     "pr_labels": ["review queue"], "others": 10, "other_drafts": [False] * 10, "other_review_queue": [False] * 10,
     "expect_removed": BOTH, "closed": False, "warned": False},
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


class PrIntakeTests(unittest.TestCase):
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
            encoding="utf-8", capture_output=True, timeout=120, check=True,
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
                removed = sorted(call.split(":", 1)[1] for call in calls if call.startswith("removeLabel:"))
                self.assertEqual(removed, sorted(scenario.get("expect_removed", [])), calls)
                expected_closed = scenario.get("closed", False)
                expected_wip = scenario.get("adds_wip_limit", False)
                self.assertEqual("addLabels:open PR limit" in calls, expected_closed, calls)
                self.assertEqual("addLabels:WIP limit" in calls, expected_wip, calls)
                self.assertEqual("close" in calls, expected_closed, calls)
                self.assertEqual("warning" in calls, scenario.get("warned", False), calls)
                self.assertEqual("createComment" in calls, expected_closed or expected_wip, calls)

    def test_persistent_api_failure_names_the_status_request_and_reason(self):
        calls = self.results["persistent API failure reports a machine-readable code"]
        thrown = [call for call in calls if call.startswith("THREW:")]
        self.assertEqual(len(thrown), 1, calls)
        message = thrown[0].removeprefix("THREW:")
        self.assertIn("PR_INTAKE_API_HTTP_503:", message)
        self.assertIn("GET https://api.github.com/repos/boykopovar/AnyPS5/pulls/14000", message)
        self.assertIn("Service Unavailable", message)


if __name__ == "__main__":
    unittest.main()
