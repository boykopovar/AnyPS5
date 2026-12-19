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
      get: async () => ({
        data: {
          state: 'open',
          base: { ref: 'main' },
          user: { login: scenario.pr_author || 'author' },
          draft: scenario.pr_draft ?? false,
          labels: scenario.pr_labels || [],
          author_association: scenario.pr_author_association || 'CONTRIBUTOR'
        }
      }),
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
      createComment: async (params) => { calls.push('createComment'); return { data: {} }; },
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

OLD_TIER_SCENARIOS = [
    {"name": "opened inside the limit (0 merged)", "action": "opened", "permission": "read", "merged": 0, "others": 0,
     "label_removed": False, "closed": False, "warned": False},
    {"name": "reopened inside the limit with 0 merged", "action": "reopened", "permission": "read", "merged": 0, "others": 0,
     "label_removed": True, "closed": False, "warned": False},
    {"name": "reopened over the limit (0 merged)", "action": "reopened", "permission": "read", "merged": 0, "others": 1,
     "label_removed": False, "closed": True, "warned": False},
    {"name": "reopened inside the limit with 1 merged", "action": "reopened", "permission": "read", "merged": 1,
     "others": 0, "label_removed": True, "closed": False, "warned": False},
    {"name": "reopened inside the limit with 19 merged", "action": "reopened", "permission": "read", "merged": 19,
     "others": 0, "label_removed": True, "closed": False, "warned": False},
    {"name": "opened inside the limit with 5 merged", "action": "opened", "permission": "read", "merged": 5,
     "others": 0, "label_removed": False, "closed": False, "warned": False},
]

EXEMPTION_SCENARIOS = [
    {"name": "reopened by a maintainer (write permission)", "action": "reopened", "permission": "write", "merged": 0, "others": 0,
     "label_removed": True, "closed": False, "warned": False},
    {"name": "reopened by a maintainer (admin permission)", "action": "reopened", "permission": "admin", "merged": 0, "others": 0,
     "label_removed": True, "closed": False, "warned": False},
    {"name": "reopened by a maintainer (maintain permission)", "action": "reopened", "permission": "maintain", "merged": 0, "others": 0,
     "label_removed": True, "closed": False, "warned": False},
    {"name": "reopened when permission check fails", "action": "reopened", "permissionError": True,
     "merged": 0, "others": 0, "label_removed": True, "closed": False, "warned": True},
    {"name": "reopened by bot (author_association BOT)", "action": "reopened", "permission": "read", "merged": 0, "others": 0,
     "pr_author_association": "BOT", "label_removed": True, "closed": False, "warned": False},
    {"name": "reopened by bot (login ends with [bot])", "action": "reopened", "permission": "read", "merged": 0, "others": 0,
     "sender_login": "dependabot[bot]", "label_removed": True, "closed": False, "warned": False},
    {"name": "ready_for_review by maintainer", "action": "ready_for_review", "permission": "write", "merged": 25, "others": 15,
     "label_removed": True, "closed": False, "warned": False},
    {"name": "opened by a maintainer (write permission)", "action": "opened", "permission": "write", "merged": 0, "others": 3,
     "label_removed": True, "closed": False, "warned": False},
    {"name": "opened over the open PR limit as a maintainer is exempt", "action": "opened", "permission": "write", "merged": 0, "others": 5,
     "label_removed": True, "closed": False, "warned": False},
    {"name": "opened over the WIP cap as a maintainer is exempt", "action": "opened", "permission": "write", "merged": 30, "others": 15,
     "label_removed": True, "closed": False, "warned": False},
]

LABEL_EDGE_SCENARIOS = [
    {"name": "reopened when label already gone (404)", "action": "reopened", "permission": "read", "merged": 1,
     "others": 0, "removeError": 404, "label_removed": True, "closed": False, "warned": False},
    {"name": "reopened when label removal fails (500)", "action": "reopened", "permission": "read", "merged": 1,
     "others": 0, "removeError": 500, "label_removed": True, "closed": False, "warned": True},
]

WIP_SCENARIOS = [
    {"name": "ready_for_review at cap (10 active)", "action": "ready_for_review", "permission": "read", "merged": 25,
     "others": 10, "other_drafts": [False]*10, "other_review_queue": [False]*10,
     "label_removed": True, "closed": False, "warned": False},
    {"name": "ready_for_review under cap (9 active)", "action": "ready_for_review", "permission": "read", "merged": 30,
     "others": 9, "other_drafts": [False]*9, "other_review_queue": [False]*9,
     "label_removed": True, "closed": False, "warned": False},
    {"name": "ready_for_review over cap (11 active)", "action": "ready_for_review", "permission": "read", "merged": 30,
     "others": 11, "other_drafts": [False]*11, "other_review_queue": [False]*11,
     "label_removed": True, "closed": False, "warned": False, "adds_wip_limit": True},
    {"name": "ready_for_review with 10 active + 5 drafts -> allowed", "action": "ready_for_review", "permission": "read", "merged": 25,
     "others": 15, "other_drafts": [False]*10 + [True]*5, "other_review_queue": [False]*15,
     "label_removed": True, "closed": False, "warned": False},
    {"name": "ready_for_review with 10 active + 3 in review queue -> allowed", "action": "ready_for_review", "permission": "read", "merged": 25,
     "others": 13, "other_drafts": [False]*13, "other_review_queue": [False]*10 + [True]*3,
     "label_removed": True, "closed": False, "warned": False},
    {"name": "ready_for_review mixed active/review/draft", "action": "ready_for_review", "permission": "read", "merged": 40,
     "others": 15, "other_drafts": [False]*7 + [False]*3 + [True]*5, "other_review_queue": [False]*7 + [True]*3 + [False]*5,
     "label_removed": True, "closed": False, "warned": False},
    {"name": "opened over cap (11 active)", "action": "opened", "permission": "read", "merged": 25,
     "others": 10, "other_drafts": [False]*10, "other_review_queue": [False]*10,
     "label_removed": True, "closed": False, "warned": False, "adds_wip_limit": True},
    {"name": "reopened over cap (11 active)", "action": "reopened", "permission": "read", "merged": 30,
     "others": 10, "other_drafts": [False]*10, "other_review_queue": [False]*10,
     "label_removed": True, "closed": False, "warned": False, "adds_wip_limit": True},
    {"name": "reopened with trigger PR in list at cap", "action": "reopened", "permission": "read", "merged": 25,
     "others": 10, "other_drafts": [False]*10, "other_review_queue": [False]*10,
     "label_removed": True, "closed": False, "warned": False},
    {"name": "ready_for_review already has WIP limit label", "action": "ready_for_review", "permission": "read", "merged": 25,
     "others": 11, "other_drafts": [False]*11, "other_review_queue": [False]*11,
     "pr_labels": ["WIP limit"], "label_removed": True, "closed": False, "warned": False, "adds_wip_limit": True},
]

REGRESSION_SCENARIOS = [
    {"name": "reopened inside limit 1-19 merged (regression)", "action": "reopened", "permission": "read", "merged": 10,
     "others": 0, "label_removed": True, "closed": False, "warned": False},
    {"name": "opened inside limit 0 merged (regression)", "action": "opened", "permission": "read", "merged": 0,
     "others": 0, "label_removed": False, "closed": False, "warned": False},
]

SCENARIOS = OLD_TIER_SCENARIOS + EXEMPTION_SCENARIOS + LABEL_EDGE_SCENARIOS + WIP_SCENARIOS + REGRESSION_SCENARIOS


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
                self.assertFalse([call for call in calls if call.startswith("THREW")], calls)
                has_remove_open = any(c.startswith("removeLabel:open PR limit") for c in calls)
                has_remove_wip = any(c.startswith("removeLabel:WIP limit") for c in calls)
                expected_remove = scenario.get("label_removed", False)
                if expected_remove:
                    self.assertTrue(has_remove_open or has_remove_wip, f"expected removeLabel call, got {calls}")
                has_add_open = any("open PR limit" in c for c in calls if c.startswith("addLabels:"))
                has_add_wip = any("WIP limit" in c for c in calls if c.startswith("addLabels:"))
                expected_closed = scenario.get("closed", False)
                expected_wip = scenario.get("adds_wip_limit", False)
                if expected_closed:
                    self.assertTrue(has_add_open, f"expected open PR limit addLabels, got {calls}")
                if expected_wip:
                    self.assertTrue(has_add_wip, f"expected WIP limit addLabels, got {calls}")
                self.assertEqual("close" in calls, expected_closed, calls)
                self.assertEqual("warning" in calls, scenario.get("warned", False), calls)
                if expected_closed or expected_wip:
                    self.assertIn("createComment", calls, calls)


if __name__ == "__main__":
    unittest.main()
