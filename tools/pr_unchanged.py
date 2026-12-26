import argparse
import errno
import io
import json
import os
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pr_labels

LABEL = "already in main"
MARKER = "<!-- pr-already-in-main -->"
PAGE_SIZE = 50
MAX_FILES = 100
WRITE_PAUSE = 1.0

QUERY = """
query($owner: String!, $name: String!, $base: String!, $baseRef: String!, $after: String, $size: Int!) {
  repository(owner: $owner, name: $name) {
    ref(qualifiedName: $baseRef) { target { ... on Commit { oid tree { oid } } } }
    pullRequests(states: OPEN, baseRefName: $base, first: $size, after: $after) {
      pageInfo { hasNextPage endCursor }
      nodes {
        number
        headRefOid
        labels(first: 50) { nodes { name } }
        potentialMergeCommit { tree { oid } parents(first: 2) { nodes { oid tree { oid } } } }
      }
    }
  }
}
"""


class MainChanged(ValueError):
    pass


def comment(base, target="main"):
    return (f"{MARKER}\nMerging this pull request would not change `{target}`: GitHub's test merge of it into `{target}` at {base[:10]} "
            f"has the same files as that commit, and no file it touches has changed in `{target}` since, including its mode and type. Its changes look merged already, "
            "possibly through another pull request. Nothing is closed automatically. Close it if it is superseded, or push what is "
            f"still missing; the `{LABEL}` label goes away once merging would change `{target}` again.")


def listed(connection, context="a connection"):
    if not isinstance(connection, dict) or not isinstance(connection.get("nodes"), list):
        raise ValueError(f"expected {context} with nodes")
    return connection["nodes"]


def graphql(query, **variables):
    args = ["api", "graphql", "-f", f"query={query}"]
    for key, value in variables.items():
        args += ["-F" if isinstance(value, int) else "-f", f"{key}={value}"]
    page = json.loads(pr_labels.gh(*args))
    if page.get("errors"):
        raise ValueError(str(page["errors"])[:300])
    return page["data"]


def candidate(node):
    if not isinstance(node, dict):
        raise ValueError("pull request node must be an object")
    number = node.get("number")
    if type(number) is not int or number <= 0:
        raise ValueError("pull request needs a positive integer number")
    labels = set()
    for label in listed(node.get("labels"), "pull request labels connection"):
        if not isinstance(label, dict) or not isinstance(label.get("name"), str):
            raise ValueError(f"pull request #{number} has a malformed label node")
        labels.add(label["name"])
    merge = node.get("potentialMergeCommit")
    head = node.get("headRefOid")
    if merge is None:
        return {"number": number, "labels": labels, "base": None,
                "head": head if isinstance(head, str) and head else None,
                "merge_head_matches": False}
    if not isinstance(merge, dict):
        raise ValueError(f"pull request #{number} has a malformed potential merge commit")
    merge_tree = merge.get("tree")
    if not isinstance(merge_tree, dict) or not isinstance(merge_tree.get("oid"), str):
        raise ValueError(f"pull request #{number} potential merge commit has no tree oid")
    parents = listed(merge.get("parents"))
    if not parents:
        return {"number": number, "labels": labels, "base": None, "head": head,
                "merge_head_matches": False}
    for index, parent in enumerate(parents):
        if not isinstance(parent, dict):
            ordinal = "first" if index == 0 else "second"
            raise ValueError(f"pull request #{number} has a malformed {ordinal} merge parent")
    if len(parents) != 2:
        return {"number": number, "labels": labels, "base": None, "head": head,
                "merge_head_matches": False}
    first_parent, second_parent = parents
    if not isinstance(first_parent.get("oid"), str):
        raise ValueError(f"pull request #{number} has a malformed first merge parent")
    first_tree = first_parent.get("tree")
    if not isinstance(first_tree, dict) or not isinstance(first_tree.get("oid"), str):
        raise ValueError(f"pull request #{number} first merge parent has no tree oid")
    if not isinstance(head, str) or not head:
        return {"number": number, "labels": labels, "base": None, "head": None,
                "merge_head_matches": False}
    if second_parent.get("oid") != head:
        return {"number": number, "labels": labels, "base": None, "head": head,
                "merge_head_matches": False}
    if merge_tree["oid"] != first_tree["oid"]:
        return {"number": number, "labels": labels, "base": None, "head": head,
                "merge_head_matches": True}
    return {"number": number, "labels": labels, "base": first_parent["oid"], "head": head,
            "merge_head_matches": True}


def pagination_cursor(connection, seen, label):
    cursor = connection["pageInfo"]["endCursor"]
    if not isinstance(cursor, str) or not cursor:
        raise ValueError(f"{label} page has no cursor")
    if cursor in seen:
        raise ValueError(f"{label} pagination did not advance")
    seen.add(cursor)
    return cursor


def fetch(repo, base="main"):
    owner, name = repo.split("/", 1)
    prs, after, main = [], None, None
    seen = set()
    numbers = set()
    while True:
        variables = {"owner": owner, "name": name, "base": base, "baseRef": f"refs/heads/{base}", "size": PAGE_SIZE}
        if after:
            variables["after"] = after
        data = graphql(QUERY, **variables)["repository"]
        ref = data.get("ref")
        if not isinstance(ref, dict) or not isinstance(ref.get("target"), dict) or not ref["target"].get("oid"):
            raise ValueError(f"base branch {base} not found")
        page_main = ref["target"]["oid"]
        if main is not None and page_main != main:
            raise MainChanged(f"{base} changed while reading open pull requests")
        main = page_main
        connection = data["pullRequests"]
        more = connection["pageInfo"]["hasNextPage"]
        if more:
            after = pagination_cursor(connection, seen, "open pull request")
        for node in listed(connection):
            pr = candidate(node)
            if pr["number"] in numbers:
                raise ValueError(f"open pull request #{pr['number']} appeared more than once")
            numbers.add(pr["number"])
            prs.append(pr)
        if not more:
            return main, prs


def touched(repo, number):
    out = pr_labels.gh("api", "--paginate", f"repos/{repo}/pulls/{number}/files?per_page=100",
                       "--jq", "[.[] | .filename, (.previous_filename // empty)]")
    return sorted(set(pr_labels.decode_pages(out)))


def unchanged_since(repo, base, main, paths):
    owner, name = repo.split("/", 1)
    folders = sorted({path.rpartition("/")[0] for path in paths})
    fields = []
    for index, folder in enumerate(folders):
        for prefix, commit in (("b", base), ("m", main)):
            fields.append(f"{prefix}{index}: object(expression: {json.dumps(commit + ':' + folder)}) "
                          "{ ... on Tree { entries { name mode type oid } } }")
    query = "query($owner: String!, $name: String!) { repository(owner: $owner, name: $name) { " + " ".join(fields) + " } }"
    data = graphql(query, owner=owner, name=name)["repository"]

    def entry(prefix, path):
        folder, _, leaf = path.rpartition("/")
        tree = data[f"{prefix}{folders.index(folder)}"]
        if tree is None:
            return None
        if not isinstance(tree.get("entries"), list):
            return "not a folder"
        return next(((item["mode"], item["type"], item["oid"]) for item in tree["entries"] if item["name"] == leaf), None)

    return all(entry("b", path) == entry("m", path) for path in paths)


def commented(repo, number):
    out = pr_labels.gh("api", "--paginate", f"repos/{repo}/issues/{number}/comments",
                       "--jq", f'[.[] | select(.body | contains("{MARKER}"))] | length')
    return sum(int(count) for count in out.split())


def head_matches(repo, number, expected):
    owner, name = repo.split("/", 1)
    query = """query($owner: String!, $name: String!, $number: Int!) {
      repository(owner: $owner, name: $name) { pullRequest(number: $number) { headRefOid } }
    }"""
    data = graphql(query, owner=owner, name=name, number=number)
    repository = data.get("repository") if isinstance(data, dict) else None
    pull_request = repository.get("pullRequest") if isinstance(repository, dict) else None
    if not isinstance(pull_request, dict) or not isinstance(pull_request.get("headRefOid"), str):
        raise ValueError(f"cannot verify current head for pull request #{number}")
    return pull_request["headRefOid"] == expected

def post_comment(repo, number, body):
    try:
        pr_labels.gh("api", "-X", "POST", f"repos/{repo}/issues/{number}/comments", "-f", f"body={body}", attempts=1)
    except subprocess.CalledProcessError as error:
        try:
            if commented(repo, number):
                return
        except (subprocess.CalledProcessError, ValueError, KeyError, TypeError) as check_error:
            post_error = (error.stderr or str(error)).strip()
            check_error_text = (check_error.stderr or str(check_error)).strip()
            raise ValueError(f"comment POST failed ({post_error}); marker lookup failed ({check_error_text})") from error
        raise


def confirmed(repo, main, pr):
    if not pr.get("merge_head_matches", True):
        return None
    if pr["base"] is None:
        return False
    if pr["base"] == main:
        return True
    paths = touched(repo, pr["number"])
    if not paths or len(paths) > MAX_FILES:
        return False
    return unchanged_since(repo, pr["base"], main, paths)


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
    parser = argparse.ArgumentParser(description="Label open pull requests whose merge would not change the base branch.")
    parser.add_argument("--dry-run", action="store_true", help="print the planned changes and write nothing")
    parser.add_argument("--base", default="main", help="target base branch to query (default: main)")
    args = parser.parse_args(argv)
    try:
        repo = pr_labels.repository()
        for attempt in range(2):
            try:
                head, prs = fetch(repo) if args.base == "main" else fetch(repo, args.base)
                break
            except MainChanged as error:
                if attempt:
                    raise
                print(f"{error}; retrying once", file=sys.stderr)
    except subprocess.CalledProcessError as error:
        parser.error((error.stderr or str(error)).strip())
    except (ValueError, KeyError, TypeError, RecursionError) as error:
        parser.error(f"cannot read pull requests: {error}")
    failed = []
    for pr in prs:
        try:
            hit = confirmed(repo, head, pr)
            head_moved = False
            if hit is not None and hit != (LABEL in pr["labels"]):
                if not args.dry_run:
                    if hit and not head_matches(repo, pr["number"], pr["head"]):
                        head_moved = True
                        write_stdout(f"skipped #{pr['number']}: head changed after estimation\n")
                    else:
                        write_stdout(f"changed #{pr['number']}: {'+' if hit else '-'}{LABEL}\n")
                        pr_labels.gh("pr", "edit", str(pr["number"]), "-R", repo, "--add-label" if hit else "--remove-label", LABEL)
                        time.sleep(WRITE_PAUSE)
                else:
                    write_stdout(f"would change #{pr['number']}: {'+' if hit else '-'}{LABEL}\n")
            if hit and not commented(repo, pr["number"]):
                if args.dry_run:
                    write_stdout(f"would comment on #{pr['number']}\n")
                elif head_moved:
                    pass
                elif not head_matches(repo, pr["number"], pr["head"]):
                    write_stdout(f"skipped #{pr['number']}: head changed after estimation\n")
                else:
                    body = comment(pr["base"]) if args.base == "main" else comment(pr["base"], args.base)
                    post_comment(repo, pr["number"], body)
                    write_stdout(f"commented on #{pr['number']}\n")
                    time.sleep(WRITE_PAUSE)
        except subprocess.CalledProcessError as error:
            failed.append(pr["number"])
            print(f"cannot check #{pr['number']}: {(error.stderr or '').strip()}", file=sys.stderr)
        except (ValueError, KeyError, TypeError, RecursionError) as error:
            failed.append(pr["number"])
            print(f"cannot read #{pr['number']}: {error}", file=sys.stderr)
    if failed:
        sys.exit(f"{len(failed)} pull requests not checked: {', '.join(f'#{number}' for number in failed)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
