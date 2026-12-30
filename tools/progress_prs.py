import argparse
import errno
import heapq
import io
import json
import os
import stat
import subprocess
import sys
import tempfile
from datetime import datetime, timezone
from pathlib import Path
from uuid import uuid4

import pr_overlap
import progress

ROOT = Path(__file__).resolve().parent.parent
REMOTE = "https://github.com"
REFS = "refs/open-pr-progress"


def git(root, *args, check=True):
    result = subprocess.run(["git", *args], cwd=root, capture_output=True, text=True, encoding="utf-8")
    if check and result.returncode:
        raise RuntimeError(result.stderr.strip() or f"git {' '.join(args)} failed with {result.returncode}")
    return result


def timestamp():
    return datetime.now(timezone.utc).isoformat(timespec="seconds").replace("+00:00", "Z")


def collect_open_prs(repo, root, namespace=REFS, base="main"):
    pr_overlap.REPO = repo
    remote = f"{REMOTE}/{repo}.git"
    pull_requests = pr_overlap.open_prs(base)
    git(root, "fetch", "--no-tags", "--no-write-fetch-head", "-q", remote, f"+refs/heads/{base}:{namespace}/base")
    numbers = sorted(pull_requests)
    for number in numbers:
        pull_requests[number]["ref"] = f"{namespace}/{number}"
    for start in range(0, len(numbers), pr_overlap.FETCH_REFS):
        batch = numbers[start:start + pr_overlap.FETCH_REFS]
        refspecs = [head_refspec(pull_requests[number]) for number in batch]
        if git(root, "fetch", "--no-tags", "--no-write-fetch-head", "-q", remote, *refspecs, check=False).returncode:
            for number in batch:
                fetch_head(root, remote, number, pull_requests[number])
    return pull_requests, git(root, "rev-parse", f"{namespace}/base").stdout.strip()


def head_refspec(pr):
    return f"+{pr['sha']}:{pr['ref']}"


def fetch_head(root, remote, number, pr):
    result = git(root, "fetch", "--no-tags", "--no-write-fetch-head", "-q", remote, head_refspec(pr), check=False)
    if result.returncode and "not our ref" not in result.stderr:
        raise RuntimeError(result.stderr.strip() or f"could not fetch the head of pull request #{number}")
    if result.returncode:
        pr["unavailable"] = True


def closed_dependency_status(repo, number):
    out = subprocess.run(["gh", "api", f"repos/{repo}/pulls/{number}"], capture_output=True, text=True,
                         encoding="utf-8")
    if out.returncode:
        error = out.stderr.strip()
        if error.endswith("(HTTP 404)"):
            return None
        raise RuntimeError(f"could not inspect dependency pull request #{number}: {error}")
    try:
        data = json.loads(out.stdout)
    except json.JSONDecodeError:
        raise RuntimeError(f"GitHub returned invalid data for dependency pull request #{number}")
    if not isinstance(data, dict):
        raise RuntimeError(f"GitHub returned an invalid response for dependency pull request #{number}")
    if "merged_at" not in data:
        raise RuntimeError(f"GitHub omitted the merge status for dependency pull request #{number}")
    merged_at = data["merged_at"]
    if merged_at is None:
        return None
    if not isinstance(merged_at, str) or not merged_at.strip():
        raise RuntimeError(f"GitHub returned an invalid merge status for dependency pull request #{number}")
    merge_sha = data.get("merge_commit_sha")
    if merge_sha is None:
        raise RuntimeError(f"GitHub omitted the merge commit for dependency pull request #{number}")
    if not isinstance(merge_sha, str) or not merge_sha.strip():
        raise RuntimeError(f"GitHub returned an invalid merge commit for dependency pull request #{number}")
    return merge_sha.strip()


def is_ancestor(root, ancestor, descendant):
    result = git(root, "merge-base", "--is-ancestor", ancestor, descendant, check=False)
    if result.returncode not in (0, 1):
        raise RuntimeError(result.stderr.strip() or f"git merge-base --is-ancestor failed with {result.returncode}")
    return result.returncode == 0


def dependency_order(pull_requests, root, base_sha, repo):
    dependencies = {number: set(pr["depends"]) for number, pr in pull_requests.items()}
    excluded = {}
    closed_dependencies = {}
    for number, required in dependencies.items():
        pr = pull_requests[number]
        if pr.get("unavailable"):
            excluded[number] = "head_unavailable"
            continue
        if is_ancestor(root, pr["sha"], base_sha):
            required.clear()
            continue
        missing = required - pull_requests.keys()
        for dependency in sorted(missing):
            if dependency not in closed_dependencies:
                merge_sha = closed_dependency_status(repo, dependency)
                closed_dependencies[dependency] = bool(
                    merge_sha and is_ancestor(root, merge_sha, base_sha)
                )
            if not closed_dependencies[dependency]:
                excluded[number] = "unresolved_dependency"
                break
            dependencies[number].discard(dependency)
    pending = set(pull_requests) - excluded.keys()
    dependents = {number: [] for number in pending}
    for number in pending:
        dependencies[number].intersection_update(pending)
        for required in dependencies[number]:
            dependents[required].append(number)
    ready = [number for number in pending if not dependencies[number]]
    heapq.heapify(ready)
    order = []
    while pending:
        if not ready:
            cycles = set()
            for start in pending:
                reachable = list(dependencies[start] & pending)
                visited = set()
                while reachable:
                    number = reachable.pop()
                    if number == start:
                        cycles.add(start)
                        break
                    if number in visited:
                        continue
                    visited.add(number)
                    reachable.extend(dependencies[number] & pending)
            for number in cycles:
                excluded[number] = "dependency_cycle"
            completed = cycles
        else:
            number = heapq.heappop(ready)
            order.append(number)
            completed = {number}
        pending.difference_update(completed)
        for number in completed:
            for dependent in dependents[number]:
                if dependent in pending:
                    dependencies[dependent].remove(number)
                    if not dependencies[dependent]:
                        heapq.heappush(ready, dependent)
    return order, excluded


def make_commit(root, tree, current, head):
    result = git(root, "-c", "user.name=open-pr-progress", "-c", "user.email=open-pr-progress@invalid", "commit-tree",
                 tree, "-p", current, "-p", head, "-m", "open PR progress estimate")
    return result.stdout.strip()


def integrate_pull_requests(root, pull_requests, base_sha, repo):
    order, excluded = dependency_order(pull_requests, root, base_sha, repo)
    current = base_sha
    included = set()
    for number in order:
        pr = pull_requests[number]
        if dependencies_blocked(pr, excluded) and not is_ancestor(root, pr["sha"], base_sha):
            excluded[number] = "dependency_excluded"
            continue
        result = git(root, "-c", "core.quotePath=false", "merge-tree", "--write-tree", "--name-only",
                     "--no-messages", "-z", current, pr["ref"], check=False)
        lines = result.stdout.rstrip("\0").split("\0")
        if result.returncode not in (0, 1) or not lines or not lines[0]:
            raise RuntimeError(f"could not integrate pull request #{number}: {result.stderr.strip()}")
        if result.returncode:
            excluded[number] = "conflict"
            continue
        current = make_commit(root, lines[0], current, pr["ref"])
        included.add(number)
    return current, included, excluded


def dependencies_blocked(pr, excluded):
    return bool(pr["depends"] & excluded.keys())


def measure(root, commit):
    previous_prx = progress.PRX
    with tempfile.TemporaryDirectory(prefix="anyps5-open-pr-progress-") as directory:
        tree = Path(directory) / "tree"
        git(root, "worktree", "add", "--detach", str(tree), commit)
        try:
            progress.PRX = tree / "core" / "libs" / "prx"
            libraries = progress.collect_libraries()
        finally:
            progress.PRX = previous_prx
            git(root, "worktree", "remove", "--force", str(tree), check=False)
    return {key: libraries[key] for key in ("done", "total", "percent")}


def estimate(repo, root, base="main", explain=False):
    namespace = f"{REFS}/{uuid4().hex}"
    try:
        pull_requests, base_sha = (collect_open_prs(repo, root, namespace) if base == "main"
                                   else collect_open_prs(repo, root, namespace, base))
        baseline = measure(root, base_sha)
        combined_sha, included, excluded = integrate_pull_requests(root, pull_requests, base_sha, repo)
        potential = measure(root, combined_sha)
        result = {"available": True, "generated_at": timestamp(), "base_sha": base_sha,
                  "baseline": baseline, "potential": potential,
                  "pull_requests": {"open": len(pull_requests), "included": len(included),
                                    "excluded": len(excluded)},
                  "excluded_reasons": {reason: sum(value == reason for value in excluded.values())
                                       for reason in sorted(set(excluded.values()))}}
        if explain:
            result["pull_request_details"] = [
                {"number": number, "head_sha": pull_requests[number]["sha"], "included": number in included,
                 "reason": excluded.get(number),
                 "excluded_dependencies": sorted(pull_requests[number]["depends"] & excluded.keys())}
                for number in sorted(pull_requests)
            ]
        return result
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        return {"available": False, "generated_at": timestamp(), "reason": str(error)}
    finally:
        try:
            refs = git(root, "for-each-ref", "--format=%(refname)", namespace, check=False)
        except OSError:
            refs = None
        if refs is not None and refs.returncode == 0:
            try:
                for ref in refs.stdout.splitlines():
                    git(root, "update-ref", "-d", ref, check=False)
            except OSError:
                pass


def write_stdout(text):
    if sys.stdout is None:
        return
    try:
        sys.stdout.write(text)
        sys.stdout.flush()
    except OSError as error:
        if not (isinstance(error, BrokenPipeError) or (sys.platform == "win32" and error.errno == errno.EINVAL)):
            raise
        redirected = False
        try:
            devnull = os.open(os.devnull, os.O_WRONLY)
        except OSError:
            devnull = None
        if devnull is not None:
            try:
                os.dup2(devnull, sys.stdout.fileno())
                redirected = True
            except (AttributeError, OSError, ValueError):
                pass
            finally:
                os.close(devnull)
        if not redirected:
            sys.stdout = io.StringIO()


def main(argv=None):
    parser = argparse.ArgumentParser(description="estimate PRX library progress after combining open pull requests")
    parser.add_argument("--repo", default=os.environ.get("GITHUB_REPOSITORY", "boykopovar/AnyPS5"))
    parser.add_argument("--base", default="main", help="target base branch for open pull requests")
    parser.add_argument("--root", type=Path, default=ROOT, help="Git checkout used for fetching and scanning")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--explain", action="store_true", help="include each open pull request's estimate result")
    args = parser.parse_args(argv)
    try:
        output_info = args.output.lstat()
    except FileNotFoundError:
        output_info = None
    except OSError as error:
        parser.error(f"{args.output}: {error.strerror or error}")
    if output_info is not None:
        try:
            output_info = args.output.stat()
        except FileNotFoundError:
            output_info = None
        except OSError as error:
            parser.error(f"{args.output}: {error.strerror or error}")
        if output_info is not None and stat.S_ISDIR(output_info.st_mode):
            parser.error(f"--output must be a file, not a directory: {args.output}")
    try:
        ancestor = args.output.parent
        while True:
            try:
                ancestor_info = ancestor.lstat()
                break
            except FileNotFoundError:
                if ancestor == ancestor.parent:
                    ancestor_info = None
                    break
                ancestor = ancestor.parent
        if ancestor_info is not None:
            ancestor_info = ancestor.stat()
    except OSError as error:
        parser.error(f"{args.output}: {error.strerror or error}")
    if ancestor_info is not None and not stat.S_ISDIR(ancestor_info.st_mode):
        parser.error(f"{args.output}: {ancestor} is not a directory")
    result = (estimate(args.repo, args.root, args.base, explain=True) if args.explain
              else estimate(args.repo, args.root, args.base))
    try:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    except OSError as error:
        parser.error(f"{args.output}: {error.strerror or error}")
    write_stdout(json.dumps(result, indent=2) + "\n")
    return 0 if result["available"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
