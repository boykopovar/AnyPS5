import json
import os
import re
import subprocess
import sys
from pathlib import Path
from urllib.parse import quote


TEST = "guest_import_audit"
CHECK = "Import resolution evidence"
API_ERRORS = (subprocess.CalledProcessError, subprocess.TimeoutExpired, json.JSONDecodeError)
SOURCES = ("core/relinker/", "core/libs/nid/")
TOOLS = ("tools/import_audit.py", "tools/nid_names.py")
WIRING = {".github/workflows/build.yml", ".github/workflows/build-linux.yml", "CMakeLists.txt", "core/relinker/CMakeLists.txt",
          "tools/tests/test_import_audit.py",
          *(f"core/relinker/relinker/tests/{name}.py" for name in (
              "guest_import_fixtures", "test_guest_deferred_dependencies", "test_guest_import_audit",
              "test_guest_intel_trampolines", "test_guest_module_directories", "test_guest_module_identity",
              "test_linux_guest_qualified_imports", "test_linux_load_alignment", "test_windows_import_modules"))}
WORKFLOWS = {
    "pull_request": ("build.yml", "Build", ""),
    "workflow_dispatch": ("build-manual.yml", "Manual build", "build / "),
}
JOBS = {
    "linux": ("Linux", "linux"),
    "linux / linux": ("Linux", "linux"),
    "windows": ("Windows", "windows-latest"),
    "relinker (ubuntu-latest, g++)": ("Linux", "ubuntu-latest"),
    "relinker (windows-latest, g++)": ("Windows", "windows-latest"),
}
MERGED = re.compile(r"PR #([1-9]\d{0,15}) at ([0-9a-f]{40}) merged into main at ([0-9a-f]{40})")
START = re.compile(r"Start\s+(\d+): guest_import_audit(?: \(run \d+/\d+\))?")
END = re.compile(r"(?:\d+/\d+\s+)?Test\s+#(\d+): guest_import_audit\s+\.*\s*(.*)")


def api(path, *, data=None, pages=False):
    command = ["gh", "api", f"repos/{os.environ['GITHUB_REPOSITORY']}/{path}"]
    if pages:
        command.extend(["--paginate", "--slurp"])
    if data is not None:
        command.extend(["--input", "-", "--silent"])
    if path.endswith("/logs"):
        try:
            raw = subprocess.check_output([*command, "--allow-escape-sequences"], stderr=subprocess.PIPE, timeout=60)
        except subprocess.CalledProcessError as error:
            if b"unknown flag: --allow-escape-sequences" not in error.stderr:
                raise
            raw = subprocess.check_output(command, stderr=subprocess.PIPE, timeout=60)
        return [re.sub(r"^\d{4}-\d\d-\d\dT[0-9:.]+Z\s+", "", line).strip()
                for line in raw.decode(errors="replace").splitlines()]
    result = subprocess.run(command, input=json.dumps(data).encode() if data else None,
                            capture_output=True, check=True, timeout=60)
    if data is None:
        return json.loads(result.stdout)


def build_inputs(lines):
    members = []
    bases = set()
    for line in lines:
        if line.startswith("PR #"):
            match = MERGED.fullmatch(line)
            if not match:
                return None
            number, head, base = match.groups()
            members.append((number, head))
            bases.add(base)
    if len(bases) != 1 or len(members) > 40 or len({n for n, _ in members}) != len(members):
        return None
    return bases.pop(), members


def outcome(text):
    if re.fullmatch(r"Passed\s+\d+(?:\.\d+)? sec", text):
        return "passed"
    if text.startswith(("***Skipped", "***Not Run")):
        return "skipped"
    if re.match(r"[^*]*\*\*\*(?:Failed|Timeout|Exception)", text):
        return "failed"
    return "unrecognized result"


def audit_result(lines):
    records = [line for line in lines if re.match(r"(?:Start\s+|(?:\d+/\d+\s+)?Test\s+#)\d+: guest_import_audit(?:\s|$)", line)]
    if not records:
        return "not observed"
    starts = [START.fullmatch(line) for line in records[::2]]
    ends = [END.fullmatch(line) for line in records[1::2]]
    if len(starts) != len(ends) or not all(starts + ends) or len({match.group(1) for match in starts + ends}) != 1:
        return "incomplete result"
    results = [outcome(match.group(2)) for match in ends]
    if set(results[:-1]) <= {"failed"}:
        return "passed after a retry" if len(results) > 1 and results[-1] == "passed" else results[-1]
    return "repeated test"


def observation(job, base, members):
    if job["conclusion"] not in ("success", "failure"):
        return "not observed"
    merges = [step["conclusion"] for step in job["steps"] if step["name"] == "Merge the pull request into main"]
    if merges != ["success"] or JOBS[job["name"]][1] not in job["labels"]:
        return "unconfirmed job or merge"
    try:
        lines = api(f"actions/jobs/{job['id']}/logs")
    except API_ERRORS:
        return "log unavailable"
    fields = {"ref": base, "PR_NUMBER": " ".join(n for n, _ in members), "PR_HEAD": " ".join(h for _, h in members)}
    for key, value in fields.items():
        prefix = key + ": "
        if [line for line in lines if line.startswith(prefix)] != [prefix + value]:
            return "checkout mismatch"
    return audit_result(lines) if base in lines else "checkout unconfirmed"


def candidate(base, head, pr):
    comparison = api(f"compare/{base}...{head}?per_page=1")
    files = comparison.get("files")
    if (not files or len(files) >= 300 or len(files) != pr["changed_files"]
            or any(f["status"] == "renamed" and not f.get("previous_filename") for f in files)):
        return True, "Incomplete file list"
    paths = {f[key] for f in files for key in ("filename", "previous_filename") if key in f}
    selected = any(p.startswith(SOURCES) or p in TOOLS for p in paths)
    return selected, "Review changes to the build or test definition" if paths & WIRING else None


def reported(head, number):
    pages = api(f"commits/{head}/check-runs?check_name={quote(CHECK)}&filter=all&per_page=100", pages=True)
    for check in (check for page in pages for check in page["check_runs"]):
        match = re.fullmatch(rf"{number}:(\d+):(\d+)", check["external_id"] or "")
        if (match and check["head_sha"] == head and check["name"] == CHECK
                and (check["app"] or {}).get("slug") == "github-actions" and check["status"] == "completed"):
            yield tuple(map(int, match.groups())), check


def outranks(previous, check, build, conclusion):
    return check["conclusion"] in ("success", "failure") and (previous > build or conclusion == "action_required")


def superseded(head, number, build, conclusion):
    checks = list(reported(head, number))
    for previous, check in checks:
        if (check["conclusion"] == conclusion and previous == build or outranks(previous, check, build, conclusion)
                or check["conclusion"] == "neutral" and previous > build):
            return True
    latest = max(((check["id"], check["conclusion"]) for _, check in checks), default=(0, None))
    return conclusion == "neutral" and latest[1] == "neutral"


def keep_newest_last(head, number, build, conclusion):
    while True:
        checks = list(reported(head, number))
        newer = [(previous, check["id"], check) for previous, check in checks if outranks(previous, check, build, conclusion)]
        if not newer:
            return
        build, latest, check = max(newer, key=lambda item: item[:2])
        if latest == max(check["id"] for _, check in checks):
            return
        conclusion = check["conclusion"]
        api("check-runs", data={key: check[key] for key in ("name", "head_sha", "external_id", "details_url", "status",
                                                          "conclusion")}
            | {"output": {key: check["output"][key] for key in ("title", "summary")}})


def publish_check(head, number, build, conclusion, link, title, body):
    api("check-runs", data={"name": CHECK, "head_sha": head, "external_id": f"{number}:{build[0]}:{build[1]}",
                            "details_url": link, "status": "completed", "conclusion": conclusion,
                            "output": {"title": title, "summary": body}})
    keep_newest_last(head, number, build, conclusion)


def platform_result(records):
    results = {result for _, result in records} - {"not observed"}
    if "failed" in results:
        return "failed"
    return "passed" if results and results <= {"passed", "passed after a retry"} else "missing"


def verdict(platforms):
    results = {platform: platform_result(records) for platform, records in platforms.items()}
    for result, conclusion, title in (("failed", "failure", "Failed on"), ("missing", "action_required", "No result for")):
        names = [platform for platform, value in results.items() if value == result]
        if names:
            return conclusion, f"{title} {' and '.join(names)}"
    return "success", "Passed on Linux and Windows"


def pull_request_input(run):
    owner = run["head_repository"]["owner"]["login"]
    branch = quote(f"{owner}:{run['head_branch']}", safe="")
    pulls = [p for p in api(f"pulls?state=open&base=main&head={branch}") if p["head"]["sha"] == run["head_sha"]]
    return ("main", [(str(pulls[0]["number"]), run["head_sha"])]) if len(pulls) == 1 else None


def current(pr, head, run):
    if pr["state"] != "open" or pr["base"]["ref"] != "main" or pr["head"]["sha"] != head:
        return False
    if run["event"] == "workflow_dispatch":
        return True
    return (pr["head"]["ref"] == run["head_branch"] and pr["head"]["repo"]
            and pr["head"]["repo"]["id"] == run["head_repository"]["id"])


def report_imports(run, publish):
    repo = os.environ["GITHUB_REPOSITORY"]
    event = run["event"]
    if event not in WORKFLOWS:
        return
    file, name, prefix = WORKFLOWS[event]
    if (run["repository"]["full_name"] != repo or run["path"] != f".github/workflows/{file}"
            or run["name"] != name or not run["head_repository"]
            or run["status"] != "completed"
            or run["workflow_id"] != api(f"actions/workflows/{file}")["id"]):
        return
    if event == "workflow_dispatch" and (run["head_branch"] != "main" or run["head_repository"]["full_name"] != repo):
        return
    run_id, attempt = run["id"], run["run_attempt"]
    listing = api(f"actions/runs/{run_id}/attempts/{attempt}/jobs?per_page=100")
    jobs = listing["jobs"]
    if len(jobs) != listing["total_count"] or any(
            j["run_id"] != run_id or j["run_attempt"] != attempt or j["head_sha"] != run["head_sha"] for j in jobs):
        return
    stray = [j["name"] for j in jobs if not j["name"].startswith(prefix)]
    if stray:
        print(f"No check: the job name {stray[0]!r} does not start with {prefix!r}.")
        return
    jobs = [j | {"name": j["name"].removeprefix(prefix)} for j in jobs]
    gates = [j for j in jobs if j["name"] == "eligibility" and j["conclusion"] == "success"]
    try:
        inputs = build_inputs(api(f"actions/jobs/{gates[0]['id']}/logs")) if len(gates) == 1 else None
    except API_ERRORS:
        if event != "pull_request":
            raise
        inputs = None
    if not inputs and event == "pull_request":
        inputs = pull_request_input(run)
        jobs = []
    if not inputs:
        print("Cannot identify the ordered Build inputs.")
        return
    base, members = inputs
    if event == "pull_request" and (len(members) != 1 or members[0][1] != run["head_sha"]):
        return
    targets = []
    unrelated = []
    warnings = []
    failed = []
    for number, head in members:
        try:
            pr = api(f"pulls/{number}")
            selected, warning = candidate(base, head, pr)
        except API_ERRORS:
            warnings.append(f"#{number} · Could not verify changed files")
            failed.append(number)
            continue
        if warning:
            warnings.append(f"#{number} · {warning}")
        if current(pr, head, run):
            (targets if selected else unrelated).append((number, head))

    link = f"https://github.com/{repo}/actions/runs/{run_id}"
    results = {"Linux": [], "Windows": []}
    for job in jobs if targets else []:
        if job["name"] not in JOBS:
            continue
        platform = JOBS[job["name"]][0]
        result = observation(job, base, members)
        results[platform].append((job, result))
        if result == "passed after a retry":
            warnings.append(f"{TEST} passed only after a retry on {platform}")
    summary = [f"[Build {run_id}]({link}) · attempt {attempt} · base {base}", "",
               "In merge order: " + ", ".join(f"#{n} at {sha}" for n, sha in members)]
    if len(members) > 1:
        summary.append("Combined build. Results cannot be attributed to an individual PR.")
    summary.extend(warnings)
    for platform, records in results.items():
        summary.extend(["", f"**{platform}**"])
        if not records:
            summary.append("- No matching job")
        for job, result in records:
            summary.append(f"- [{job['name']}]({link}/job/{job['id']}) · job {job['conclusion']} · {TEST} {result}")
    summary.extend(["", "Skipped or missing results do not count. A maintainer Build including this head can supply them."])
    conclusion, title = verdict(results)
    if warnings and conclusion == "success":
        title += "; review the warnings"
    reports = [(number, head, conclusion, title, summary) for number, head in targets]
    reports += [(number, head, "neutral", "Not applicable", ["No import resolution file changed."])
                for number, head in unrelated]
    for number, head, conclusion, title, summary in reports:
        try:
            if publish and superseded(head, number, (run_id, attempt), conclusion):
                keep_newest_last(head, number, (run_id, attempt), conclusion)
                continue
            if not current(api(f"pulls/{number}"), head, run):
                continue
            body = f"PR #{number} · {head}\n\n" + "\n".join(summary)
            print(title, body, sep="\n")
            if publish:
                publish_check(head, number, (run_id, attempt), conclusion, link, title, body)
        except API_ERRORS:
            failed.append(number)
    if failed:
        raise RuntimeError("Could not process PRs: " + ", ".join(failed))


def preview(run_id):
    if not re.fullmatch(r"[1-9][0-9]*", run_id):
        sys.exit("Pass a Build run ID to preview its import audit evidence.")
    os.environ.setdefault("GITHUB_REPOSITORY", "boykopovar/AnyPS5")
    try:
        report_imports(api(f"actions/runs/{run_id}"), False)
    except (OSError, RuntimeError, *API_ERRORS) as error:
        detail = (getattr(error, "stderr", None) or b"").decode(errors="replace").strip()
        sys.exit(detail or str(error))


if __name__ == "__main__":
    if len(sys.argv) == 2:
        preview(sys.argv[1])
    elif os.environ.get("GITHUB_EVENT_NAME") == "workflow_run":
        trigger = json.loads(Path(os.environ["GITHUB_EVENT_PATH"]).read_text(encoding="utf-8"))["workflow_run"]
        build = api(f"actions/runs/{trigger['id']}")
        if build["run_attempt"] == trigger["run_attempt"]:
            report_imports(build, True)
    else:
        sys.exit("Pass a Build run ID to preview its import audit evidence.")
