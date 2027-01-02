import argparse
import errno
import io
import json
import os
import re
import subprocess
import sys
import tempfile
import time
import urllib.parse
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import performance_compare

UNBLOCKS = re.compile(r'^ {0,3}(?:[-*+][ \t]+)?Unblocks:[ \t]*([^\r\n]*(?:\r?\n[ \t]*[-*][ \t]+(?!\[[ xX]\])[^\r\n]*)*)',
                      re.M)
CHECKLIST_UNBLOCKS = re.compile(r"^[ \t]*-[ \t]*\[[ xX]\][ \t]*Unblocks:[ \t]*([^\r\n]*(?:\r?\n[ \t]*[-*][ \t]+(?!\[[ xX]\])[^\r\n]*)*)", re.M)
TITLE_ID = re.compile(r"(?<![A-Za-z0-9])[A-Z]{4}\d{5}(?!\d)")
NONE = re.compile(r"[-*_ \t\r\n]*none\b", re.I)
PERF = re.compile(r"perf(\(|!?:)")
PERF_SCOPE = re.compile(r"perf\(([^)]*)\)")
UNCAPTURED_SCOPES = {"build", "ci", "tools"}
FENCE = re.compile(r"(?:```|~~~)[^\r\n]*\r?\n(.*?)(?:```|~~~)", re.S)
BLOCK_FENCE = re.compile(r"^ {0,3}(`{3,}|~{3,})([^\r\n]*)")
MARKER = "<!-- pr-labels-perf -->"
UNBLOCKS_LABEL = "unblocks title"
PERF_LABEL = "perf"
MISSING_LABEL = "perf numbers missing"
MANAGED = {UNBLOCKS_LABEL, PERF_LABEL, MISSING_LABEL}
WRITE_PAUSE = 1.0
COMMENT = (f"{MARKER}\nThis pull request is labeled `perf`, so it needs the summary line of a capture on `main` and one with the change, "
           "from the same title, scene and machine, as the Performance report form asks. "
           "Please paste both `aps5-summary.jsonl` lines, attach the two traces and add the output of `tools/trace_digest.py`.")
TRANSIENT_HTTP_STATUS = re.compile(r"\bHTTP(?:/\d(?:\.\d)?)?\s+(?:status(?:\s+code)?\s+)?(?:500|502|503|504)\b|\bstatus(?:\s+code)?\s*[:= ]\s*(?:500|502|503|504)\b|\breturned error:\s*(?:500|502|503|504)\b", re.I)


def gh(*args, attempts=3, delay=0.5):
    for attempt in range(attempts):
        try:
            result = subprocess.run(["gh", *args], capture_output=True, text=True, encoding="utf-8")
        except FileNotFoundError as error:
            raise ValueError("GitHub CLI 'gh' is required on PATH") from error
        if result.returncode == 0:
            return result.stdout
        transient = bool(TRANSIENT_HTTP_STATUS.search(result.stderr)) or any(phrase in result.stderr for phrase in (
            "server error", "connection reset", "Connection reset", "timed out", "i/o timeout", "TLS handshake", "stream error:", "unexpected EOF",
            "A connection attempt failed because the connected party did not properly respond",
            "An existing connection was forcibly closed by the remote host",
            "An established connection was aborted"))
        if attempt + 1 == attempts or not transient:
            raise subprocess.CalledProcessError(result.returncode, ["gh", *args], output=result.stdout, stderr=result.stderr)
        time.sleep(delay * (2 ** attempt))


def repository():
    return os.environ.get("GITHUB_REPOSITORY") or gh("repo", "view", "--json", "nameWithOwner", "--jq", ".nameWithOwner").strip()


REMOTE_HEAD_TIMEOUT = 5


def _github_repo_slug(url):
    text = (url or "").strip().rstrip("/")
    for prefix in ("https://github.com/", "http://github.com/", "ssh://git@github.com/", "ssh://git@github.com:22/", "git@github.com:"):
        if text.lower().startswith(prefix):
            slug = text[len(prefix):].removesuffix(".git").strip("/")
            if "/" in slug:
                return slug.lower()
            return None
    return None


def _advertised_remote_head_branch(remote):
    try:
        with tempfile.TemporaryFile(mode="w+b") as out:
            result = subprocess.run(
                ["git", "ls-remote", "--symref", "--quiet", "--", remote, "HEAD"],
                stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.DEVNULL, timeout=REMOTE_HEAD_TIMEOUT,
            )
            if result.returncode == 0:
                if result.stdout is not None:
                    text = result.stdout.decode("utf-8", "replace") if isinstance(result.stdout, bytes) else result.stdout
                else:
                    out.seek(0)
                    text = out.read().decode("utf-8", "replace")
                for line in text.splitlines():
                    if line.startswith("ref: ") and line.endswith("\tHEAD"):
                        target = line[5:-5].strip()
                        if target.startswith("refs/heads/"):
                            return target.removeprefix("refs/heads/")
    except (OSError, subprocess.TimeoutExpired):
        return None
    return None


def _remote_head_branch(remote):
    advertised = _advertised_remote_head_branch(remote)
    if advertised:
        return advertised
    try:
        result = subprocess.run(
            ["git", "symbolic-ref", "--quiet", f"refs/remotes/{remote}/HEAD"],
            capture_output=True, text=True, encoding="utf-8", errors="replace",
        )
    except OSError:
        return None
    prefix = f"refs/remotes/{remote}/"
    if result.returncode == 0 and result.stdout.strip().startswith(prefix):
        return result.stdout.strip().removeprefix(prefix)
    return None


def _matching_remotes(repo):
    try:
        result = subprocess.run(["git", "remote"], capture_output=True, text=True, encoding="utf-8", errors="replace")
    except OSError:
        return []
    if result.returncode != 0:
        return []
    configured = [line.strip() for line in result.stdout.splitlines() if line.strip()]
    ordered = [r for r in ("upstream", "origin") if r in configured] + [r for r in configured if r not in ("upstream", "origin")]
    target = repo.strip().lower()
    matches = []
    for remote in ordered:
        try:
            url = subprocess.run(["git", "remote", "get-url", remote], capture_output=True, text=True, encoding="utf-8", errors="replace")
        except OSError:
            return matches
        if url.returncode == 0 and _github_repo_slug(url.stdout) == target:
            matches.append(remote)
    return matches


def default_base_branch(repo=None):
    for var in ("PR_LABELS_BASE", "GITHUB_BASE_REF"):
        value = os.environ.get(var, "").strip()
        if value:
            return value.removeprefix("refs/heads/")
    remotes = _matching_remotes(repo) if repo and repo.strip() else ("upstream", "origin")
    for remote in remotes:
        branch = _remote_head_branch(remote)
        if branch:
            return branch
    return "main"


def strip_comments(body):
    return re.sub(r"<!--.*?-->", "", body or "", flags=re.S)


def strip_examples(body):
    outside = []
    fence = ""
    comment = False
    for line in body.split("\n"):
        if fence:
            marker = BLOCK_FENCE.match(line)
            if marker and marker[1][0] == fence[0] and len(marker[1]) >= len(fence) and not marker[2].strip(" \t"):
                fence = ""
            outside.append("")
            continue
        visible = []
        cursor = 0
        while cursor < len(line):
            if comment:
                end = line.find("-->", cursor)
                if end < 0:
                    cursor = len(line)
                    break
                cursor = end + 3
                comment = False
                continue
            start = line.find("<!--", cursor)
            if start < 0:
                visible.append(line[cursor:])
                break
            visible.append(line[cursor:start])
            end = line.find("-->", start + 4)
            if end < 0:
                comment = True
                cursor = len(line)
                break
            cursor = end + 3
        clean = "".join(visible)
        marker = BLOCK_FENCE.match(clean)
        if marker and (marker[1].startswith("~") or "`" not in marker[2]):
            fence = marker[1]
            outside.append("")
        else:
            outside.append(clean)
    return "\n".join(outside)


def title_ids(body):
    body = strip_examples(body or "")
    checklist = CHECKLIST_UNBLOCKS.search(body)
    match = checklist if checklist and checklist.group(1).strip() else UNBLOCKS.search(body)
    return set(TITLE_ID.findall(match.group(1))) if match and not NONE.match(match.group(1)) else set()


def is_perf(title):
    return bool(PERF.match(title or ""))


def needs_capture(title):
    if not is_perf(title):
        return False
    scope = PERF_SCOPE.match(title or "")
    if not scope:
        return True
    parts = [part.strip().lower() for part in scope.group(1).split(",")]
    return not (parts and all(part in UNCAPTURED_SCOPES for part in parts))


def has_numbers(body):
    body = strip_comments(body)
    candidates = [line.strip() for line in body.splitlines()] + [block.strip() for block in FENCE.findall(body)]
    summaries = []
    for text in candidates:
        if not text.startswith("{"):
            continue
        try:
            summary = json.loads(text, object_pairs_hook=performance_compare.unique_json_object)
            if isinstance(summary, dict):
                summary = performance_compare.validate(summary)
                for earlier in summaries:
                    if earlier["commit"] != summary["commit"] and not performance_compare.compare(earlier, summary)["configuration_differences"]:
                        return True
                summaries.append(summary)
        except (ValueError, RecursionError):
            continue
    return False


def labels_for(pr):
    wanted = set()
    if title_ids(pr["body"]):
        wanted.add(UNBLOCKS_LABEL)
    if is_perf(pr["title"]):
        wanted.add(PERF_LABEL)
        if needs_capture(pr["title"]) and not has_numbers(pr["body"]):
            wanted.add(MISSING_LABEL)
    current = set(pr["labels"])
    return wanted - current, (MANAGED & current) - wanted


def decode_pages(out):
    decoder = json.JSONDecoder()
    offset = 0
    items = []
    pages = 0
    while offset < len(out):
        while offset < len(out) and out[offset].isspace():
            offset += 1
        if offset == len(out):
            break
        page, offset = decoder.raw_decode(out, offset)
        if not isinstance(page, list):
            raise ValueError("gh api --paginate returned a non-array page")
        pages += 1
        items.extend(page)
    if not pages:
        raise ValueError("gh api --paginate returned no JSON pages")
    return items


def pull(data):
    if not isinstance(data, dict):
        raise ValueError("pull request must be an object")
    if type(data.get("number")) is not int or data["number"] <= 0:
        raise ValueError("pull request number must be a positive integer")
    if not isinstance(data.get("title"), str) or data.get("state") not in ("open", "closed"):
        raise ValueError("pull request needs a string title and an open or closed state")
    if "body" not in data or (data["body"] is not None and not isinstance(data["body"], str)):
        raise ValueError("pull request body must be a string or null")
    labels = data.get("labels")
    if not isinstance(labels, list) or any(not isinstance(label, dict) or not isinstance(label.get("name"), str) for label in labels):
        raise ValueError("pull request labels must be objects with string names")
    return {"number": data["number"], "title": data["title"], "body": data["body"] or "",
            "labels": [label["name"] for label in data["labels"]], "state": data["state"]}


def commented(repo, number):
    out = gh("api", "--paginate", f"repos/{repo}/issues/{number}/comments",
             "--jq", f'[.[] | select(.body | contains("{MARKER}"))] | length')
    counts = out.split()
    if not counts:
        raise ValueError("marker-count response is empty")
    total = 0
    for count in counts:
        try:
            value = int(count)
        except ValueError as error:
            raise ValueError(f"invalid marker count: {count!r}") from error
        if value < 0:
            raise ValueError(f"marker count must be nonnegative: {count!r}")
        total += value
    return total


def process(repo, pr, dry_run, comment=True):
    if pr["state"] != "open":
        return set(), set(), False
    add, remove = labels_for(pr)
    wants_comment = comment and (MISSING_LABEL in add or (MISSING_LABEL in pr["labels"] and MISSING_LABEL not in remove))
    post = wants_comment and not commented(repo, pr["number"])
    if not dry_run:
        if add or remove:
            args = ["pr", "edit", str(pr["number"]), "-R", repo]
            if add:
                args += ["--add-label", ",".join(sorted(add))]
            if remove:
                args += ["--remove-label", ",".join(sorted(remove))]
            gh(*args)
        if post:
            gh("api", "-X", "POST", f"repos/{repo}/issues/{pr['number']}/comments", "-f", f"body={COMMENT}", attempts=1)
    return add, remove, post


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
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="backslashreplace")
    if hasattr(sys.stderr, "reconfigure"):
        sys.stderr.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="Label pull requests from their title and template fields.")
    which = parser.add_mutually_exclusive_group(required=True)
    which.add_argument("--pr", type=int, help="label one pull request")
    which.add_argument("--all", action="store_true", help="label every open pull request")
    parser.add_argument("--base", help="base branch for --all (default: PR_LABELS_BASE / GITHUB_BASE_REF, remote HEAD, or main)")
    parser.add_argument("--dry-run", action="store_true", help="print the planned changes and write nothing")
    parser.add_argument("--json", action="store_true", help="emit a dry-run plan as JSON")
    args = parser.parse_args(argv)
    if args.pr is not None and args.pr < 1:
        parser.error("--pr must be positive")
    if args.pr is not None and args.base is not None:
        parser.error("--base is only used with --all")
    if args.base is not None:
        args.base = args.base.strip()
        if not args.base:
            parser.error("--base must not be empty")
    if args.json and not args.dry_run:
        parser.error("--json requires --dry-run")
    try:
        repo = repository()
        if args.pr is not None:
            prs = [pull(json.loads(gh("api", f"repos/{repo}/pulls/{args.pr}")))]
        else:
            base = urllib.parse.quote((args.base or default_base_branch(repo)).strip(), safe="")
            prs = [pull(data) for data in decode_pages(gh("api", "--paginate", f"repos/{repo}/pulls?state=open&base={base}&per_page=100"))]
    except subprocess.CalledProcessError as error:
        parser.error((error.stderr or str(error)).strip())
    except (ValueError, RecursionError) as error:
        parser.error(f"cannot read pull requests: {error}")
    failed, plans = [], []
    for pr in prs:
        try:
            add, remove, post = process(repo, pr, args.dry_run, comment=args.pr is not None)
        except (subprocess.CalledProcessError, ValueError) as error:
            failed.append(pr["number"])
            detail = (error.stderr or str(error)).strip() if isinstance(error, subprocess.CalledProcessError) else str(error)
            plans.append({"number": pr["number"], "error": detail})
            print(f"cannot label #{pr['number']}: {detail}", file=sys.stderr)
            continue
        plans.append({"number": pr["number"], "add": sorted(add), "remove": sorted(remove),
                      "comment_marker": MARKER if post else None})
        if args.json:
            continue
        if add or remove or post:
            plan = [f"+{label}" for label in sorted(add)] + [f"-{label}" for label in sorted(remove)] + (["comment"] if post else [])
            write_stdout(f"{'would change' if args.dry_run else 'changed'} #{pr['number']}: {' '.join(plan)}\n")
            if args.all and not args.dry_run:
                time.sleep(WRITE_PAUSE)
    if args.json:
        write_stdout(json.dumps({"repository": repo, "plans": plans, "failed": failed}, sort_keys=True) + "\n")
        return int(bool(failed))
    if failed:
        sys.exit(f"{len(failed)} pull requests not labeled: {', '.join(f'#{number}' for number in failed)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
