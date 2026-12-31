import json
import os
import queue
import re
import shutil
import subprocess
import threading
import tempfile
import unittest
from pathlib import Path

WORKFLOW = Path(__file__).resolve().parents[2] / ".github/workflows/build.yml"
CLOSED_WORKFLOW = WORKFLOW.with_name("build-closed-pr.yml")

HARNESS = r"""
console.error("eligibility: harness-start", process.pid, process.version);
const fs = require('fs');
const readline = require('readline');
const script = fs.readFileSync(process.argv[2], 'utf8');
const AsyncFunction = Object.getPrototypeOf(async () => {}).constructor;
const input = readline.createInterface({ input: process.stdin, crlfDelay: Infinity });

async function run(scenario) {
  const calls = [];
  const outputs = {};
  const warnings = [];
  let summary = '';
  const github = {
    rest: {
      pulls: {
        get: async () => ({ data: { state: 'open', base: { ref: 'main' }, head: { sha: 'head' }, mergeable: true, user: { login: 'author' } } }),
        listFiles: async () => ({ data: [] })
      },
      repos: {
        listCommits: async (params) => {
          calls.push(['listCommits', params.sha, params.author]);
          return { data: scenario.commits };
        },
        getBranch: async () => ({ data: { commit: { sha: 'main' } } }),
        getCollaboratorPermissionLevel: async () => ({ data: { permission: 'write' } }),
        getContent: async () => ({ data: { content: Buffer.from(scenario.workflow ?? '').toString('base64') } })
      },
      search: {
        issuesAndPullRequests: async (params) => {
          calls.push(['search', params.q]);
          if (scenario.search === null) {
            throw Object.assign(new Error('API rate limit exceeded'), { status: 403 });
          }
          return { data: scenario.search };
        }
      }
    },
    paginate: async () => scenario.files.map((file) => typeof file === 'string' ? { filename: file } : file)
  };
  const context = {
    eventName: scenario.manual ? 'workflow_dispatch' : 'pull_request',
    actor: 'maintainer',
    repo: { owner: 'owner', repo: 'project' },
    payload: { pull_request: { number: 7, head: { sha: 'head' }, user: { login: 'author' } } }
  };
  const core = {
    setOutput: (name, value) => { outputs[name] = value; },
    info: () => {},
    warning: (message) => { warnings.push(String(message)); },
    summary: { addRaw: (text) => { summary += text; return { write: async () => {} }; } }
  };
  try {
    await new AsyncFunction('github', 'context', 'core', script)(github, context, core);
    return { outputs, warnings, calls, summary };
  } catch (error) {
    return { error: String(error), outputs, warnings, calls, summary };
  }
}

input.on('line', (line) => {
  run(JSON.parse(line)).then((result) => process.stdout.write(JSON.stringify(result) + '\n'));
});
"""


def gate_script():
    lines = WORKFLOW.read_text(encoding="utf-8").splitlines()
    start = next(index for index, line in enumerate(lines) if line.strip() == "id: gate")
    start = next(index for index in range(start, len(lines)) if lines[index].strip() == "script: |") + 1
    indent = len(lines[start]) - len(lines[start].lstrip())
    script = []
    for line in lines[start:]:
        if line.strip() and len(line) - len(line.lstrip()) < indent:
            break
        script.append(line[indent:])
    return "\n".join(script)


class RelinkerEligibilityTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.node = shutil.which("node")
        if not cls.node:
            raise unittest.SkipTest("the eligibility script runs in node")
        cls.temp = tempfile.TemporaryDirectory()
        cls.root = Path(cls.temp.name)
        (cls.root / "harness.js").write_text(HARNESS, encoding="utf-8")
        (cls.root / "gate.js").write_text(gate_script(), encoding="utf-8")
        environment = dict(os.environ, PR_NUMBER="7", GITHUB_TRIGGERING_ACTOR="maintainer")
        cls.process = subprocess.Popen(
            [cls.node, "harness.js", "gate.js"], cwd=cls.root, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, encoding="utf-8", bufsize=1,
            env=environment,
        )

    @classmethod
    def tearDownClass(cls):
        if cls.process.poll() is None:
            cls.process.stdin.close()
            try:
                cls.process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                cls.process.kill()
                cls.process.wait()
        for stream in (cls.process.stdin, cls.process.stdout, cls.process.stderr):
            stream.close()
        cls.temp.cleanup()

    def run_gate(self, commits, search, files=("core/relinker/main.cpp",), manual=False, workflow=None):
        self.process.stdin.write(json.dumps({
            "commits": commits, "search": search, "files": list(files), "manual": manual, "workflow": workflow,
        }) + "\n")
        self.process.stdin.flush()
        response = queue.Queue(maxsize=1)
        threading.Thread(target=lambda: response.put(self.process.stdout.readline()), daemon=True).start()
        try:
            line = response.get(timeout=90)
        except queue.Empty:
            self.process.kill()
            self.process.wait()
            stderr = self.process.stderr.read()
            self.fail(f"{self.node}: stderr:\n{stderr}\n" + "eligibility harness did not answer within 90 seconds")
        if not line:
            stderr = self.process.stderr.read() if self.process.poll() is not None else ""
            self.fail(f"eligibility harness exited with status {self.process.poll()}: {stderr}")
        result = json.loads(line)
        self.assertNotIn("error", result, result.get("error"))
        return result

    def test_author_with_a_commit_in_main_runs_the_relinker(self):
        result = self.run_gate([{"sha": "a"}], None)
        self.assertIs(result["outputs"]["relinker"], True)
        self.assertEqual(result["calls"], [["listCommits", "main", "author"]])

    def test_pull_requests_run_one_macos_architecture_and_manual_runs_both(self):
        macos = lambda result: [host.get("architectures", "native") for host in json.loads(result["outputs"]["relinker-hosts"]) if host["os"].startswith("macos")]
        self.assertEqual(macos(self.run_gate([{"sha": "a"}], None)), ["native"])
        self.assertEqual(macos(self.run_gate([{"sha": "a"}], None, manual=True)), ["native", "x86_64"])

    def test_author_with_only_merged_pull_requests_runs_the_relinker(self):
        result = self.run_gate([], {"total_count": 12, "incomplete_results": False, "items": []})
        self.assertIs(result["outputs"]["relinker"], True)
        self.assertEqual(result["calls"], [["listCommits", "main", "author"],
                                           ["search", "repo:owner/project is:pr is:merged base:main author:author"]])
        self.assertEqual(result["warnings"], [])

    def test_author_without_merged_pull_requests_skips_the_relinker(self):
        result = self.run_gate([], {"total_count": 0, "incomplete_results": False, "items": []})
        self.assertIs(result["outputs"]["relinker"], False)
        self.assertEqual(result["warnings"], [])
        self.assertIn("no commit or merged pull request in main was found for the author", result["summary"])

    def test_failed_search_skips_the_relinker_with_a_warning(self):
        result = self.run_gate([], None)
        self.assertIs(result["outputs"]["relinker"], False)
        self.assertEqual(result["outputs"]["sha"], "main")
        self.assertEqual(len(result["warnings"]), 1)
        self.assertIn("API rate limit exceeded", result["warnings"][0])

    def test_incomplete_search_skips_the_relinker_with_a_warning(self):
        result = self.run_gate([], {"total_count": 3, "incomplete_results": True, "items": []})
        self.assertIs(result["outputs"]["relinker"], False)
        self.assertEqual(len(result["warnings"]), 1)
        self.assertIn("incomplete", result["warnings"][0])

    def test_pull_request_without_relinker_files_checks_no_author(self):
        result = self.run_gate([], None, files=("core/libs/tests/write_watch/a.cpp",))
        self.assertIs(result["outputs"]["relinker"], False)
        self.assertIs(result["outputs"]["write-watch"], True)
        self.assertEqual(result["calls"], [])

    def test_input_mapper_files_only_run_the_relinker_with_other_build_inputs(self):
        mapper = "tools/input-mapper/app.js"
        helper = "tools/select_tests.py"
        for files, expected in (
            ((mapper, "tools/input-mapper/tests/app.test.js"), False),
            ((mapper, "docs/user/INPUT_MAPPING.md"), False),
            ((mapper, helper), True),
            (({"filename": mapper, "previous_filename": helper},), True),
        ):
            with self.subTest(files=files):
                result = self.run_gate([{"sha": "a"}], None, files=files)
                self.assertIs(result["outputs"]["relinker"], expected)

    def test_console_measurements_and_their_replay_start_the_windows_job(self):
        for name, starts in (("known.tsv", True), ("agcargs.golden.tsv", True), ("new_family.golden.tsv", True), ("replay.cpp", True), ("CMakeLists.txt", True),
                             ("library_oracle.py", False), ("test_library_oracle.py", False), ("notes/known.tsv", False)):
            with self.subTest(name=name):
                result = self.run_gate([{"sha": "c"}], {"total_count": 1, "incomplete_results": False}, files=(f"tools/library-oracle/{name}",))
                self.assertEqual(result["outputs"]["mingw-host-tests"], starts)

    def test_write_watch_backing_test_runs_the_write_watch_job(self):
        for path in ("core/libs/tests/WriteWatchBacking.cpp", "core/libs/tests/WriteWatch.cpp"):
            with self.subTest(path=path):
                self.assertIs(self.run_gate([], None, files=(path,))["outputs"]["write-watch"], True)

    def test_relinker_build_inputs_outside_the_relinker_run_the_relinker(self):
        for path in ("core/libs/nid/src/NidCompute.cpp", "core/libs/nid/src/Sha1.cpp",
                     "core/libs/nid/include/nid/NidCompute.hpp", "core/libs/nid/include/nid/Sha1.hpp",
                     "core/libs/prx/libkernel/KernelErrors.hpp", "core/libs/prx/libkernel/DirectMemory/DirectMemory.hpp",
                     "core/libs/prx/libScePad/tests/InputCommandFile.cpp", "core/libs/prx/libScePad/include/InputCommandFile.hpp",
                     "core/shader/recompiler/IntermediateRepresentation/src/IrValue.cpp",
                     "core/shader/recompiler/ShaderCacheVersion.cmake", ".github/pull_request_template.md",
                     ".github/workflows/pr-overlap.yml"):
            with self.subTest(path=path):
                self.assertIs(self.run_gate([{"sha": "a"}], None, files=(path,))["outputs"]["relinker"], True)

    def test_files_beside_relinker_build_inputs_skip_the_relinker(self):
        for path in ("core/libs/nid/src/ElfNidPatcher.cpp", "core/libs/prx/libkernel/DirectMemory/DirectMemory.cpp",
                     "core/libs/prx/libScePad/include/Pad.hpp", ".github/workflows/labels.yml"):
            with self.subTest(path=path):
                result = self.run_gate([{"sha": "a"}], None, files=(path,))
                self.assertIs(result["outputs"]["relinker"], False)
                self.assertEqual(result["calls"], [])

    def test_workflow_edit_runs_only_the_jobs_it_touches(self):
        text = WORKFLOW.read_text(encoding="utf-8")
        lines = text.splitlines()
        for job, relinker, register_context in (("relinker-asan", True, False), ("register-context", False, True)):
            with self.subTest(job=job):
                line = next(index for index in range(lines.index(f"  {job}:"), len(lines))
                            if lines[index].strip().startswith("timeout-minutes:")) + 1
                patch = f"@@ -{line},1 +{line},1 @@\n-{lines[line - 1]}\n+{lines[line - 1]}"
                result = self.run_gate([{"sha": "a"}], None, workflow=text,
                                       files=({"filename": ".github/workflows/build.yml", "patch": patch},))
                self.assertIs(result["outputs"]["relinker"], relinker)
                self.assertIs(result["outputs"]["register-context"], register_context)
                self.assertIs(result["outputs"]["write-watch"], False)
                self.assertEqual(result["warnings"], [])

    def test_manual_run_checks_no_author(self):
        result = self.run_gate([], None, manual=True)
        self.assertIs(result["outputs"]["relinker"], True)
        self.assertEqual(result["calls"], [])
        self.assertIs(self.run_gate([], None, files=("README.md",), manual=True)["outputs"]["relinker"], False)


class EligibilityJobConditionTests(unittest.TestCase):
    def eligibility_runs(self, event_name, ref):
        lines = WORKFLOW.read_text(encoding="utf-8").splitlines()
        job = lines.index("  eligibility:")
        condition = next(line.split("if:", 1)[1].strip() for line in lines[job + 1:] if line.strip().startswith("if:"))
        expression = condition.replace("github.event_name", repr(event_name)).replace("github.ref", repr(ref))
        return eval(expression.replace("||", " or ").replace("&&", " and "), {})

    def test_manual_run_from_a_branch_runs_eligibility(self):
        self.assertTrue(self.eligibility_runs("workflow_dispatch", "refs/heads/fix/some-branch"))

    def test_pull_request_and_main_push_still_run_eligibility(self):
        self.assertTrue(self.eligibility_runs("pull_request", "refs/pull/7/merge"))
        self.assertTrue(self.eligibility_runs("push", "refs/heads/main"))

    def test_push_from_a_branch_skips_eligibility(self):
        self.assertFalse(self.eligibility_runs("push", "refs/heads/fix/some-branch"))


class EligibilityRunnerTests(unittest.TestCase):
    HOSTED = ["ubuntu-latest"]
    SELF_HOSTED = ["self-hosted", "linux", "x64", "anyps5"]

    def runner(self, event_name, ref, fork=False):
        lines = WORKFLOW.read_text(encoding="utf-8").splitlines()
        job = lines.index("  eligibility:")
        value = next(line.split("runs-on:", 1)[1].strip() for line in lines[job + 1:] if line.strip().startswith("runs-on:"))
        self.assertTrue(value.startswith("${{ ") and value.endswith(" }}"), value)
        expression = value[4:-3]
        for name, known in (("github.event_name", event_name), ("github.event.repository.fork", fork), ("github.ref", ref)):
            expression = expression.replace(name, repr(known))
        return eval(expression.replace("||", " or ").replace("&&", " and ").replace("!", " not "), {"fromJSON": json.loads})

    def test_main_push_uses_the_self_hosted_linux_runners(self):
        self.assertEqual(self.runner("push", "refs/heads/main"), self.SELF_HOSTED)

    def test_main_push_and_the_linux_job_use_the_same_runners(self):
        lines = WORKFLOW.read_text(encoding="utf-8").splitlines()
        job = lines.index("  linux:")
        labels = next(line.split("runs-on:", 1)[1].strip() for line in lines[job + 1:] if line.strip().startswith("runs-on:"))
        self.assertEqual(labels, "[" + ", ".join(self.SELF_HOSTED) + "]")

    def test_main_push_in_a_fork_uses_a_hosted_runner(self):
        self.assertEqual(self.runner("push", "refs/heads/main", fork=True), self.HOSTED)

    def test_every_other_event_uses_a_hosted_runner(self):
        for event_name, ref in (
            ("push", "refs/heads/fix/some-branch"),
            ("pull_request", "refs/pull/7/merge"),
            ("workflow_dispatch", "refs/heads/main"),
            ("workflow_dispatch", "refs/heads/fix/some-branch"),
        ):
            for fork in (False, True):
                with self.subTest(event_name=event_name, ref=ref, fork=fork):
                    self.assertEqual(self.runner(event_name, ref, fork), self.HOSTED)


class ConcurrencyGroupTests(unittest.TestCase):
    def workflow_line(self, prefix):
        lines = WORKFLOW.read_text(encoding="utf-8").splitlines()
        return next(line.strip() for line in lines if line.strip().startswith(prefix))

    def test_each_push_to_main_has_its_own_concurrency_group(self):
        group = self.workflow_line("group: build-${{ github.event_name }}-")
        self.assertIn("(github.event_name == 'push' && github.sha)", group)

    def test_pushes_are_never_cancelled_by_a_later_push(self):
        self.assertEqual(self.workflow_line("cancel-in-progress:"), "cancel-in-progress: ${{ github.event_name != 'push' }}")

    def linux_group(self, event_name, ref, run_id):
        lines = WORKFLOW.read_text(encoding="utf-8").splitlines()
        job = lines.index("  linux:")
        end = next(index for index in range(job + 1, len(lines)) if re.match(r"  [a-z-]+:$", lines[index]))
        start = lines.index("    concurrency:", job, end)
        self.assertEqual(lines[start + 2], "      cancel-in-progress: false")
        value = lines[start + 1].split("group:", 1)[1].strip()
        prefix, expression = re.fullmatch(r"(build-linux-)\$\{\{ (.+) \}\}", value).groups()
        for name, known in (("github.event_name", event_name), ("github.run_id", run_id), ("github.ref", ref)):
            expression = expression.replace(name, repr(known))
        return prefix + eval(expression.replace("||", " or ").replace("&&", " and "))

    def test_linux_builds_of_main_share_one_group(self):
        self.assertEqual(self.linux_group("push", "refs/heads/main", "1"), self.linux_group("push", "refs/heads/main", "2"))

    def test_manual_linux_builds_do_not_wait_for_main_or_each_other(self):
        groups = {self.linux_group("push", "refs/heads/main", "1"),
                  self.linux_group("workflow_dispatch", "refs/heads/main", "2"),
                  self.linux_group("workflow_dispatch", "refs/heads/main", "3")}
        self.assertEqual(len(groups), 3)

    def test_only_the_linux_job_limits_main_builds(self):
        self.assertEqual(WORKFLOW.read_text(encoding="utf-8").count("    concurrency:\n"), 1)

    def test_closing_a_pull_request_cancels_its_build_without_a_runner(self):
        self.assertIn("${{ github.event.pull_request.number ||", self.workflow_line("group: build-${{ github.event_name }}-"))
        text = CLOSED_WORKFLOW.read_text(encoding="utf-8")
        self.assertIn("  pull_request_target:\n    branches: [main]\n    types: [closed]\n", text)
        self.assertIn("concurrency:\n  group: build-pull_request-${{ github.event.pull_request.number }}\n  cancel-in-progress: true\n", text)
        self.assertIn("    if: false\n", text)
        self.assertNotIn("uses:", text)


class TestGraphCacheTests(unittest.TestCase):
    def test_both_selectors_diff_from_the_matched_cache_key(self):
        workflow = WORKFLOW.read_text(encoding="utf-8")
        sections = workflow.split("      - name: Select the tests the change reaches\n")
        self.assertEqual(len(sections), 3)
        for preceding, following in zip(sections, sections[1:]):
            restore = preceding.rsplit("      - if: ${{ inputs.select }}\n", 1)[1]
            select = following.split("\n      - ", 1)[0]
            self.assertIn("id: test-graph-cache", restore)
            self.assertIn("GRAPH_KEY: ${{ steps.test-graph-cache.outputs.cache-matched-key }}", select)
            self.assertIn('git diff --name-only --no-renames -z "$graph_base" HEAD', select)


if __name__ == "__main__":
    unittest.main()
