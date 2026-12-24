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
SOURCES = (
    "core/libs/nid/include/", "core/libs/nid/src/",
    "core/relinker/cli/src/NativeModules.",
    "core/relinker/domain/include/domain/ImportModule.",
    "core/relinker/elfpatcher/src/linux/LinuxElfPatcher.",
    "core/relinker/elfpatcher/src/linux/LinuxGuestModuleWriter.",
    "core/relinker/elfpatcher/src/windows/WindowsDependencyStubBuilder.",
    "core/relinker/elfpatcher/src/windows/WindowsExportBuilder.",
    "core/relinker/elfpatcher/src/windows/WindowsImportBuilder.",
    "core/relinker/relinker/src/analysis/UnusedNidFilter",
    "core/relinker/relinker/src/guest/GuestModuleBuilder.",
)
WIRING = {".github/workflows/build.yml", "CMakeLists.txt", "core/relinker/CMakeLists.txt",
          "tools/tests/test_import_audit.py",
          *(f"core/relinker/relinker/tests/{name}.py" for name in (
              "guest_import_fixtures", "test_guest_deferred_dependencies", "test_guest_import_audit",
              "test_guest_intel_trampolines", "test_guest_module_directories", "test_guest_module_identity",
              "test_linux_guest_qualified_imports", "test_linux_load_alignment", "test_windows_import_modules"))}
JOBS = {
    "linux": ("Linux", "linux"),
    "windows": ("Windows", "windows-latest"),
    "relinker (ubuntu-latest, g++)": ("Linux", "ubuntu-latest"),
    "relinker (windows-latest, g++)": ("Windows", "windows-latest"),
}
MERGED = re.compile(r"PR #([1-9]\d{0,15}) at ([0-9a-f]{40}) merged into main at ([0-9a-f]{40})")
START = re.compile(r"Start\s+(\d+): guest_import_audit(?: \(run (\d+)/\d+\))?")
END = re.compile(r"(?:\d+/\d+\s+)?Test\s+#(\d+): guest_import_audit\s+(?:\.+\s+)?(.*)")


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


def audit_result(lines):
    records = [line for line in lines if re.match(r"(?:Start\s+|(?:\d+/\d+\s+)?Test\s+#)\d+: guest_import_audit(?:\s|$)", line)]
    starts = [match.groups() for line in records if (match := START.fullmatch(line))]
    ends = [match.groups() for line in records if (match := END.fullmatch(line))]
    if not records:
        return "not observed"
    if len(starts) > 1 or len(ends) > 1 or (starts and starts[0][1] not in (None, "1")):
        return "retry or repeated test"
    if len(records) != 2 or not START.fullmatch(records[0]) or not ends or starts[0][0] != ends[0][0]:
        return "incomplete result"
    outcome = ends[0][1]
    if re.fullmatch(r"Passed\s+\d+(?:\.\d+)? sec", outcome):
        return "passed"
    if outcome.startswith(("***Skipped", "***Not Run")):
        return "skipped"
    if outcome.startswith(("***Failed", "***Timeout", "***Exception")):
        return "failed"
    return "unrecognized result"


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
    selected = any(p.startswith(SOURCES) or p in ("tools/import_audit.py", "tools/nid_names.py") for p in paths)
    return selected, "Review changes to the build or test definition" if paths & WIRING else None


def already_reported(head, external_id):
    pages = api(f"commits/{head}/check-runs?check_name={quote(CHECK)}&filter=all&per_page=100", pages=True)
    return any(check["head_sha"] == head and check["external_id"] == external_id
               and check["name"] == CHECK and (check["app"] or {}).get("slug") == "github-actions"
               and check["status"] == "completed" and check["conclusion"] == "neutral"
               for page in pages for check in page["check_runs"])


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
    if (run["repository"]["full_name"] != repo or run["path"] != ".github/workflows/build.yml"
            or run["name"] != "Build" or not run["head_repository"]
            or run["status"] != "completed" or event not in ("pull_request", "workflow_dispatch")
            or run["workflow_id"] != api("actions/workflows/build.yml")["id"]):
        return
    if event == "workflow_dispatch" and (run["head_branch"] != "main" or run["head_repository"]["full_name"] != repo):
        return
    run_id, attempt = run["id"], run["run_attempt"]
    listing = api(f"actions/runs/{run_id}/attempts/{attempt}/jobs?per_page=100")
    jobs = listing["jobs"]
    if len(jobs) != listing["total_count"] or any(
            j["run_id"] != run_id or j["run_attempt"] != attempt or j["head_sha"] != run["head_sha"] for j in jobs):
        return
    gates = [j for j in jobs if j["name"] == "eligibility" and j["conclusion"] == "success"]
    if len(gates) != 1:
        print("No successful eligibility job to identify the inputs.")
        return
    inputs = build_inputs(api(f"actions/jobs/{gates[0]['id']}/logs"))
    if not inputs:
        print("Cannot identify the ordered Build inputs.")
        return
    base, members = inputs
    if event == "pull_request" and (len(members) != 1 or members[0][1] != run["head_sha"]):
        return
    targets = []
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
        if selected and current(pr, head, run):
            targets.append((number, head))
    if not targets and not failed:
        print("No current PR matched the import audit paths.")
        return

    link = f"https://github.com/{repo}/actions/runs/{run_id}"
    results = {"Linux": [], "Windows": []}
    for job in jobs:
        if job["name"] not in JOBS:
            continue
        platform = JOBS[job["name"]][0]
        result = observation(job, base, members)
        results[platform].append((job, result))
    paired = attempt == 1 and run["conclusion"] == "success"
    summary = [f"[Build {run_id}]({link}) · attempt {attempt} · base {base}", "",
               "In merge order: " + ", ".join(f"#{n} at {sha}" for n, sha in members)]
    if len(members) > 1:
        summary.append("Combined build. Results cannot be attributed to an individual PR.")
    summary.extend(warnings)
    for platform, records in results.items():
        summary.extend(["", f"**{platform}**"])
        active = [result for job, result in records if job["conclusion"] != "skipped"]
        paired = paired and active == ["passed"]
        if not records:
            summary.append("- No matching job")
        for job, result in records:
            paired = paired and job["conclusion"] in ("success", "skipped")
            summary.append(f"- [{job['name']}]({link}/job/{job['id']}) · job {job['conclusion']} · {TEST} {result}")
    summary.extend(["", "Advisory log observations only. Check applicability and test wiring before relying on them.",
                    "For missing results, use a maintainer Build including this head. Skips do not count."])
    title = "Both platforms observed" if paired and not warnings else "Review needed"
    for number, head in targets:
        external_id = f"{number}:{run_id}:{attempt}"
        try:
            if publish and already_reported(head, external_id):
                continue
            if not current(api(f"pulls/{number}"), head, run):
                continue
            body = f"PR #{number} · {head}\n\n" + "\n".join(summary)
            print(title, body, sep="\n")
            if publish:
                api("check-runs", data={"name": CHECK, "head_sha": head, "external_id": external_id,
                                        "details_url": link, "status": "completed", "conclusion": "neutral",
                                        "output": {"title": title, "summary": body}})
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
