import argparse
import errno
import io
import json
import os
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import base_ref

MERGE_PULL_REQUEST = re.compile(r"^Merge pull request #(\d+)(?:\s|$)")
SQUASH_PULL_REQUEST = re.compile(r"\(#(\d+)\)$")
BASES = base_ref.CANDIDATES
PATHSPEC_CHUNK = 200
PATHSPEC_CHARS = 24000


def command_units(command):
    return len(subprocess.list2cmdline(command).encode("utf-16-le")) // 2


def pathspec_chunks(paths, fixed=()):
    base = command_units(fixed) + 1
    chunk, size = [], base
    for path in paths:
        units = command_units([path]) + 1
        if chunk and (len(chunk) >= PATHSPEC_CHUNK or size + units > PATHSPEC_CHARS):
            yield chunk
            chunk, size = [], base
        chunk.append(path)
        size += units
    if chunk:
        yield chunk


def git(repo, *args, check=True):
    result = subprocess.run(["git", "-C", str(repo), *args], capture_output=True)
    result.stdout = result.stdout.decode("utf-8", errors="replace")
    result.stderr = result.stderr.decode("utf-8", errors="replace")
    if check and result.returncode:
        raise RuntimeError(f"{repo}: git {' '.join(args[:2])} failed: {result.stderr.strip()}")
    return result


def lines(repo, *args):
    return [line for line in git(repo, *args).stdout.splitlines() if line]


def log_records(repo, *args):
    fields = git(repo, *args).stdout.split("\0")
    if fields and not fields[-1]:
        fields.pop()
    if len(fields) % 3:
        raise RuntimeError(f"{repo}: malformed NUL-delimited git log output")
    return [tuple(fields[index:index + 3]) for index in range(0, len(fields), 3)]


def names(repo, *args):
    return [name for name in git(repo, *args).stdout.split("\0") if name]


def remote_head(repo, remote):
    sym = git(repo, "symbolic-ref", "--quiet", f"refs/remotes/{remote}/HEAD", check=False)
    if sym.returncode == 0:
        target = getattr(sym, "stdout", "").strip()
        if target:
            return target
    return None


def advertised_remote_head(repo, remote):
    ls = git(repo, "ls-remote", "--symref", "--quiet", "--", remote, "HEAD", check=False)
    if ls.returncode == 0:
        for line in getattr(ls, "stdout", "").splitlines():
            if line.startswith("ref: ") and line.endswith("\tHEAD"):
                target = line[5:-5].strip()
                if target.startswith("refs/heads/"):
                    return f"refs/remotes/{remote}/{target.removeprefix('refs/heads/')}"
    return None


def default_candidates(repo):
    ordered = []
    for candidate in (remote_head(repo, "upstream"), BASES[0], remote_head(repo, "origin"), *BASES[1:]):
        if candidate and candidate not in ordered:
            ordered.append(candidate)
    return tuple(ordered)


def fetch_candidates(repo, remote):
    ordered = []
    for candidate in (advertised_remote_head(repo, remote), remote_head(repo, remote), f"refs/remotes/{remote}/main"):
        if candidate and candidate not in ordered:
            ordered.append(candidate)
    return tuple(ordered)


def resolve_base(repo, name):
    candidates = (name,) if name else default_candidates(repo)
    for candidate in candidates:
        if git(repo, "rev-parse", "--verify", "--quiet", f"{candidate}^0", check=False).returncode == 0:
            return candidate
    raise RuntimeError(f"{repo}: no base ref found ({name or ', '.join(BASES)}); fetch the upstream remote first")


def git_version(repo):
    match = re.match(r"git version (\d+)\.(\d+)", git(repo, "version", check=False).stdout)
    return (int(match.group(1)), int(match.group(2))) if match else None


def conflicts(repo, base, head):
    result = git(repo, "merge-tree", "-z", "--write-tree", "--name-only", "--no-messages", base, head, check=False)
    if result.returncode not in (0, 1):
        version = git_version(repo)
        if version and version < (2, 38):
            raise RuntimeError(f"git merge-tree --write-tree needs git 2.38 or newer; this git is {version[0]}.{version[1]}")
        raise RuntimeError(f"{repo}: git merge-tree failed: {result.stderr.strip()}")
    if result.returncode == 0:
        return []
    fields = result.stdout.split("\0")[1:]
    return fields[:fields.index("")] if "" in fields else fields


def merged_pull_requests(repo, mergebase, base, paths):
    found = {}
    if not paths:
        return found
    log = ("--literal-pathspecs", "-c", "core.quotepath=off", "log", "-z", "--first-parent", "--no-renames",
           "--format=%H%x00%h%x00%s", f"{mergebase}..{base}", "--")
    touched = set()
    for chunk in pathspec_chunks(paths, ["git", "-C", str(repo), *log]):
        touched.update(revision for revision, _, _ in log_records(repo, *log, *chunk))
    for revision, commit, subject in log_records(repo, *log):
        if revision not in touched:
            continue
        match = MERGE_PULL_REQUEST.match(subject) or SQUASH_PULL_REQUEST.search(subject)
        if match:
            found[int(match.group(1))] = commit
    return found


def report(repo, base, head, base_name=None):
    repo = git(repo, "rev-parse", "--show-toplevel").stdout.removesuffix("\n")
    found = git(repo, "merge-base", "--all", base, head, check=False)
    if found.returncode == 1:
        raise RuntimeError(f"{repo}: {head} and {base} have no common ancestor")
    if found.returncode:
        raise RuntimeError(f"{repo}: git merge-base failed: {found.stderr.strip()}")
    mergebases = sorted(found.stdout.splitlines())
    behind = int(git(repo, "rev-list", "--count", f"{head}..{base}", "--").stdout)
    ahead = int(git(repo, "rev-list", "--count", f"{base}..{head}", "--").stdout)
    if len(mergebases) > 1:
        return {
            "base": base,
            "head": head,
            "mergebase": None,
            "mergebases": mergebases,
            "mergebase_ambiguous": True,
            "behind": behind,
            "ahead": ahead,
            "conflicts": conflicts(repo, base, head),
            "shared": None,
            "shared_ambiguous": True,
            "pulls": None,
            "pulls_ambiguous": True,
        }
    mergebase = mergebases[0]
    mine = set(names(repo, "diff", "-z", "--name-only", "--no-renames", mergebase, head, "--"))
    theirs = set(names(repo, "diff", "-z", "--name-only", "--no-renames", mergebase, base, "--"))
    shared = sorted(mine & theirs)
    return {
        "base": base_name or base,
        "head": head,
        "mergebase": mergebase,
        "behind": behind,
        "ahead": ahead,
        "conflicts": conflicts(repo, base, head),
        "shared": shared,
        "pulls": merged_pull_requests(repo, mergebase, base, shared),
    }


def render(data):
    if data.get("mergebase_ambiguous"):
        bases = ", ".join(mergebase[:9] for mergebase in data["mergebases"])
        mergebase = f"multiple merge bases {bases}"
    else:
        mergebase = f"merge base {data['mergebase'][:9]}"
    out = [f"{data['head']} is {data['ahead']} ahead and {data['behind']} behind {data['base']} ({mergebase})"]
    if data["conflicts"]:
        out.append(f"merge: CONFLICT in {len(data['conflicts'])} file(s)")
        out += [f"  {name}" for name in data["conflicts"]]
    else:
        out.append("merge: clean")
    if data.get("shared_ambiguous"):
        out.append("shared paths and merged PR attribution are ambiguous across multiple best merge bases")
    elif data["shared"]:
        out.append(f"{len(data['shared'])} file(s) changed on both sides since the merge base:")
        out += [f"  {name}" for name in data["shared"]]
        if data["pulls"]:
            out.append("merged pull requests that touched them: " + ", ".join(f"#{number}" for number in sorted(data["pulls"])))
    return "\n".join(out)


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
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(errors="backslashreplace")
    parser = argparse.ArgumentParser(description="report whether a branch is in step with the upstream main before you push or test")
    parser.add_argument("--base", help="the base ref to compare against (default: remote HEAD or upstream/main, origin/main, main)")
    parser.add_argument("--head", default="HEAD", help="the branch or commit to check (default: HEAD)")
    parser.add_argument("--repo", type=Path, default=Path("."), help="the repository to check (default: the current directory)")
    parser.add_argument("--fetch", action="store_true", help="fetch the base's remote first")
    parser.add_argument("--strict", action="store_true", help="also fail when the branch is behind the base")
    parser.add_argument("--json", action="store_true", help="write the report as JSON instead of text")
    args = parser.parse_args(argv)
    try:
        def fetch(ref):
            ref = ref.removeprefix("refs/remotes/")
            remote, _, branch = ref.partition("/")
            if not branch:
                parser.error("--fetch needs a remote-tracking base such as upstream/main")
            git(args.repo, "fetch", "--quiet", "--no-recurse-submodules", "--refmap=", "--", remote,
                f"+refs/heads/{branch}:refs/remotes/{ref}")
            return f"refs/remotes/{ref}"

        fetched_base = None
        if args.fetch:
            if args.base:
                fetched_base = fetch(args.base)
            else:
                remotes = set(lines(args.repo, "remote"))
                target_remote = "upstream" if "upstream" in remotes else ("origin" if "origin" in remotes else None)
                if target_remote is not None:
                    last_error = None
                    for candidate in fetch_candidates(args.repo, target_remote):
                        if not candidate.startswith("refs/remotes/"):
                            continue
                        remote, _, branch = candidate.removeprefix("refs/remotes/").partition("/")
                        if branch and remote == target_remote:
                            result = git(args.repo, "fetch", "--quiet", "--no-recurse-submodules", "--refmap=", "--",
                                         remote, f"+refs/heads/{branch}:refs/remotes/{remote}/{branch}", check=False)
                            if result.returncode == 0:
                                fetched_base = candidate
                                break
                            if last_error is None:
                                last_error = f"{args.repo}: git fetch --quiet failed: {result.stderr.strip()}"
                    if fetched_base is None:
                        raise RuntimeError(last_error or f"{args.repo}: cannot fetch default base branch from {target_remote}")
        base = resolve_base(args.repo, fetched_base if args.fetch else (args.base or fetched_base))
        data = report(args.repo, base, args.head, args.base or fetched_base)
    except (RuntimeError, OSError) as error:
        parser.error(str(error))
    write_stdout((json.dumps(data, ensure_ascii=True) if args.json else render(data)) + "\n")
    if data["conflicts"] or (args.strict and data["behind"]):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
