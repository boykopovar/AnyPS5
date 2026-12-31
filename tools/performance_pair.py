import argparse
import json
import math
import os
import re
import statistics
import subprocess
import sys
from pathlib import Path

import performance_capture
import performance_compare
import pr_labels


TOOLS = Path(__file__).resolve().parent
SIDES = ("main", "change")
WINDOWS_SOURCE_LIMIT = 70
TITLE_ID = re.compile(r"[A-Z]{4}[0-9]{5}")
METRICS = (("Mean frame interval", lambda summary: summary["window"]["ms"] / summary["presents"]),
           ("p50 frame interval", lambda summary: summary["frame_ms"]["p50"]),
           ("p99 frame interval", lambda summary: summary["frame_ms"]["p99"]),
           ("GPU busy per present", lambda summary: summary["gpu_busy_ms_per_present"]))


def run_git(repo, *args):
    return subprocess.run(["git", "-C", str(repo), *args], capture_output=True, text=True, encoding="utf-8", errors="replace")


def git(repo, *args):
    done = run_git(repo, *args)
    if done.returncode:
        raise RuntimeError(f"git {' '.join(args)} failed in {repo}: {done.stderr.strip()}")
    return done.stdout.strip()


def merge_base(repo, main, changed):
    done = run_git(repo, "merge-base", main, changed)
    if done.returncode == 1:
        raise ValueError(f"{repo} holds no common commit of {main} and {changed[:12]}; run git fetch --unshallow in a shallow clone, "
                         "or pass --baseline")
    if done.returncode:
        raise RuntimeError(f"git merge-base failed in {repo}: {done.stderr.strip()}")
    return done.stdout.strip()


def resolve_commits(repo, remote, pull, candidate, baseline):
    remotes = git(repo, "remote").splitlines()
    remote = remote or ("upstream" if "upstream" in remotes else "origin")
    if remote not in remotes:
        raise ValueError(f"{repo} has no remote named {remote}; pass --remote")
    git(repo, "fetch", "--no-tags", remote, f"+refs/heads/main:refs/remotes/{remote}/main")
    if pull is not None:
        git(repo, "fetch", "--no-tags", remote, f"refs/pull/{pull}/head")
        candidate = "FETCH_HEAD"
    changed = git(repo, "rev-parse", "--verify", f"{candidate}^{{commit}}")
    base = git(repo, "rev-parse", "--verify", f"{baseline}^{{commit}}") if baseline else merge_base(repo, f"{remote}/main", changed)
    if base == changed:
        raise ValueError(f"the change and its base are the same commit {base[:12]}")
    return base, changed


def checkout(repo, root, commit):
    source = root / commit[:12]
    if os.name == "nt" and len(str(source)) > WINDOWS_SOURCE_LIMIT:
        raise ValueError(f"{source} has {len(str(source))} characters and the build needs at most {WINDOWS_SOURCE_LIMIT} on Windows; "
                         "use a shorter --out")
    if not source.exists():
        git(repo, "worktree", "add", "--force", "--detach", str(source), commit)
    if git(source, "rev-parse", "HEAD") != commit:
        raise ValueError(f"{source} is not at {commit[:12]}; remove it with git worktree remove")
    if git(source, "config", "--type=bool", "--default=false", "--get", "core.sparseCheckout") == "true":
        git(source, "sparse-checkout", "disable")
    git(source, "submodule", "update", "--init", "--recursive")
    if git(source, "status", "--porcelain", "--untracked-files=no"):
        raise ValueError(f"{source} has local changes; remove it with git worktree remove")
    return source


def build(source, cmake_args):
    directory = source / "build"
    for command in (["cmake", "-S", str(source), "-B", str(directory), "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
                     "-DCMAKE_C_COMPILER=gcc", "-DCMAKE_CXX_COMPILER=g++", f"-DPython3_EXECUTABLE={Path(sys.executable).as_posix()}",
                     "-DBUILD_TESTING=OFF", *cmake_args],
                    ["cmake", "--build", str(directory), "--parallel"],
                    ["cmake", "--build", str(directory), "--target", "libs", "--parallel"]):
        print("+", subprocess.list2cmdline(command), flush=True)
        if subprocess.run(command).returncode:
            raise RuntimeError(f"build failed in {directory}")
    return directory


def capture_order(rounds):
    return [side for number in range(rounds) for side in (SIDES if number % 2 == 0 else SIDES[::-1])]


def capture(title_id, build_dir, out, forwarded):
    out.mkdir(parents=True, exist_ok=True)
    earlier = set(out.glob("*/summary.json"))
    command = [sys.executable, str(TOOLS / "title_run.py"), title_id, "--build", str(build_dir), "--out", str(out),
               "--profile", "performance", "--runs", "1", *forwarded]
    code = subprocess.run(command).returncode
    written = set(out.glob("*/summary.json")) - earlier
    if len(written) != 1:
        raise RuntimeError(f"title_run.py exited with {code} and wrote {len(written)} summaries under {out}")
    directory = written.pop().parent
    document = json.loads((directory / "summary.json").read_text(encoding="utf-8"))
    entry = document["titles"][title_id]
    if entry["missing_content"]:
        raise RuntimeError(f"--content lacks {', '.join(entry['missing_content'])}, so the title ran without it")
    run = entry["runs"][0]
    if code or run.get("state") != "complete":
        raise RuntimeError(f"capture is {run.get('state')}: {run.get('reason')}; see run1 and relink.log in {directory / title_id}")
    path = directory / title_id / "run1" / "aps5-summary.jsonl"
    return {"line": path.read_text(encoding="utf-8").strip(), "summary": performance_compare.load_summary(path),
            "trace": path.with_name(run["native_summary"]["trace"]), "warnings": run["warnings"],
            "commit": document["build"]["commit"]}


def check_captures(captures, commits):
    for side in SIDES:
        for number, run in enumerate(captures[side], 1):
            summary = run["summary"]
            native, expected = summary["commit"], commits.get(side) or run["commit"]
            if len(native) < 7 or not (native.startswith(expected) or expected.startswith(native)):
                raise ValueError(f"{side} capture {number} ran commit {native}, not {expected[:12]}; rebuild the libs target")
            if summary["dirty"] is not False:
                raise ValueError(f"{side} capture {number} ran a build with local changes")
    runs = [(side, number, run["summary"]) for side in SIDES for number, run in enumerate(captures[side], 1)]
    first_side, first_number, first = runs[0]
    commits_seen = {}
    for side, number, summary in runs:
        differences = performance_compare.compare(first, summary)["configuration_differences"]
        if differences:
            raise ValueError(f"{side} capture {number} differs from {first_side} capture {first_number} in {', '.join(differences)}")
        if commits_seen.setdefault(side, summary["commit"]) != summary["commit"]:
            raise ValueError(f"the {side} captures ran different commits")
    if len(commits_seen) == 2 and len(set(commits_seen.values())) == 1:
        raise ValueError(f"both sides ran commit {first['commit']}")


def spread(values):
    return f"{min(values):.2f} to {max(values):.2f}"


def render(captures, scene, order):
    cell = performance_compare.cell
    first = captures["main"][0]["summary"]
    commits = {side: captures[side][0]["summary"]["commit"] for side in SIDES}
    machine = ", ".join(cell(first[key]) for key in ("gpu", "driver", "cpu", "os", "resolution") if first.get(key))
    lines = [f"{cell(first.get('title_id') or '')} {cell(first.get('title') or '')} {cell(first.get('content_version') or '')}".strip()
             + f", {cell(scene)}. {machine}.", "",
             f"{len(captures['main'])} captures of each build, window `{first['window']['spec']}`, in the order {', '.join(order)}. "
             "Each followed a warm-up and a restart.", "",
             f"| ms, median (range) | main {commits['main'][:12]} | change {commits['change'][:12]} | Change | Ranges |",
             "| --- | ---: | ---: | ---: | --- |"]
    for name, metric in METRICS:
        before, after = ([metric(run["summary"]) for run in captures[side]] for side in SIDES)
        middle, moved = statistics.median(before), statistics.median(after)
        percent = f" ({(moved - middle) / middle * 100:+.1f}%)" if middle else ""
        apart = max(before) < min(after) or max(after) < min(before)
        lines.append(f"| {name} | {middle:.2f} ({spread(before)}) | {moved:.2f} ({spread(after)}) | "
                     f"{moved - middle:+.2f}{percent} | {'separate' if apart else 'overlap'} |")
    chance = 200 / math.comb(sum(len(captures[side]) for side in SIDES), len(captures["main"]))
    lines += ["", f"Two equally fast builds give separate ranges by chance in {chance:.1f}% of comparisons with this number of captures. "
              "Overlapping ranges do not show a difference. The scene is the operator's description and was not verified."]
    warnings = [f"- {side} capture {number}: {warning}" for side in SIDES
                for number, run in enumerate(captures[side], 1) for warning in run["warnings"]]
    if warnings:
        lines += ["", *warnings]
    lines += ["", "<details><summary>Summary line of the first capture of each build; summaries.txt holds all</summary>", "", "```json",
              *[captures[side][0]["line"] for side in SIDES], "```", "", "</details>", ""]
    return "\n".join(lines)


def write_report(out, captures, scene, order):
    text = render(captures, scene, order)
    if not pr_labels.has_numbers(text):
        raise ValueError("the report does not satisfy the performance-number check of tools/pr_labels.py")
    report = out / "report.md"
    report.write_text(text, encoding="utf-8", newline="\n")
    summaries = out / "summaries.txt"
    summaries.write_text("".join(run["line"] + "\n" for side in SIDES for run in captures[side]), encoding="utf-8", newline="\n")
    digests = []
    for side in SIDES:
        for number, run in enumerate(captures[side], 1):
            done = subprocess.run([sys.executable, str(TOOLS / "trace_digest.py"), str(run["trace"])], capture_output=True,
                                  text=True, encoding="utf-8", errors="replace", env=dict(os.environ, PYTHONIOENCODING="utf-8"))
            if done.returncode:
                raise RuntimeError(f"trace_digest.py failed for {run['trace']}: {done.stderr.strip()}")
            digest = out / f"digest-{side}-{number}.md"
            digest.write_text(done.stdout, encoding="utf-8", newline="\n")
            digests.append(digest)
    return report, summaries, digests


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(
        description="Capture one title scene on a change and on the main commit it is based on, "
                    "and write the performance numbers a perf pull request needs.",
        epilog="--pull and --candidate build and run the code of that commit. Review it first.")
    parser.add_argument("title", help="title ID")
    parser.add_argument("--games", type=Path, action="append", required=True, help="directory searched for extracted packages")
    change = parser.add_mutually_exclusive_group(required=True)
    change.add_argument("--pull", type=int, metavar="N", help="build pull request N")
    change.add_argument("--candidate", metavar="REV", help="build a local commit or branch")
    change.add_argument("--builds", type=Path, nargs=2, metavar=("MAIN", "CHANGE"), help="use two finished build directories")
    parser.add_argument("--baseline", metavar="REV", help="commit to compare with (default: merge base with main)")
    parser.add_argument("--remote", help="remote of the project repository (default: upstream if it exists, otherwise origin)")
    parser.add_argument("--cmake-arg", action="append", default=[], metavar="ARG", help="extra configure argument, such as --cmake-arg=-DCMAKE_CXX_COMPILER=g++")
    parser.add_argument("--scene", required=True, help="description of the scene, repeated in the report")
    window = parser.add_mutually_exclusive_group(required=True)
    window.add_argument("--trace-frames", metavar="START:COUNT")
    window.add_argument("--trace-seconds", metavar="START:LENGTH")
    parser.add_argument("--rounds", type=int, default=4, help="captures of each build (default: 4)")
    parser.add_argument("--warmup-seconds", type=int, help="passed to title_run.py")
    parser.add_argument("--seconds", type=int, help="passed to title_run.py")
    parser.add_argument("--titles", type=Path, help="passed to title_run.py")
    parser.add_argument("--content", type=Path, help="passed to title_run.py")
    parser.add_argument("--out", type=Path, required=True, help="directory for sources, builds, captures and the report")
    args = parser.parse_args(argv)
    if not TITLE_ID.fullmatch(args.title):
        parser.error(f"{args.title!r} is not a title ID")
    if args.rounds < 2:
        parser.error("--rounds must be at least 2 to show the variation between runs")
    if args.builds and (args.baseline or args.cmake_arg):
        parser.error("--baseline and --cmake-arg need --pull or --candidate")
    try:
        performance_capture.parse_window(args.trace_frames or args.trace_seconds)
        out = args.out.resolve()
        out.mkdir(parents=True, exist_ok=True)
        commits = {}
        if args.builds:
            builds = dict(zip(SIDES, (path.resolve() for path in args.builds)))
        else:
            repo = TOOLS.parent
            commits = dict(zip(SIDES, resolve_commits(repo, args.remote, args.pull, args.candidate, args.baseline)))
            print(f"main {commits['main'][:12]}, change {commits['change'][:12]}", flush=True)
            builds = {side: build(checkout(repo, out, commits[side]), args.cmake_arg) for side in SIDES}
        forwarded = ["--scene", args.scene]
        for option in ("games", "trace_frames", "trace_seconds", "warmup_seconds", "seconds", "titles", "content"):
            values = getattr(args, option)
            for value in values if isinstance(values, list) else [values]:
                if value is not None:
                    forwarded += ["--" + option.replace("_", "-"), str(value)]
        order, captures = capture_order(args.rounds), {side: [] for side in SIDES}
        for number, side in enumerate(order, 1):
            print(f"capture {number} of {len(order)}: {side}. Bring the title to the same scene each time.", flush=True)
            captures[side].append(capture(args.title, builds[side], out / side, forwarded))
            check_captures(captures, commits)
        report, summaries, digests = write_report(out, captures, args.scene, order)
    except (OSError, ValueError, RuntimeError, KeyError) as error:
        parser.exit(2, f"{parser.prog}: {error}\n")
    except KeyboardInterrupt:
        parser.exit(130, f"{parser.prog}: cancelled\n")
    print(f"\npaste into the pull request: {report}\nattach the summary lines and traces:\n  {summaries}")
    for side in SIDES:
        for run in captures[side]:
            print(f"  {run['trace']}")
    print("add a digest of each build:")
    for digest in digests:
        print(f"  {digest}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
