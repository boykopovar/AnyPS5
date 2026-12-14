import subprocess

CANDIDATES = ("refs/remotes/upstream/main", "refs/remotes/origin/main", "refs/heads/main")


def remote_default_base(repo):
    for head in ("refs/remotes/upstream/HEAD", "refs/remotes/origin/HEAD"):
        found = subprocess.run(["git", "-C", str(repo), "symbolic-ref", "--quiet", head],
                               capture_output=True, text=True, encoding="utf-8", errors="replace")
        if found.returncode == 0:
            target = found.stdout.strip()
            if target:
                return target
        elif found.returncode != 1:
            detail = found.stderr.strip() or f"exit status {found.returncode}"
            raise ValueError(f"{repo}: Git could not resolve the base branch: {detail}")
    return None


def resolve(repo, name=None):
    if name:
        return name
    head_target = remote_default_base(repo)
    candidates = (head_target, *(c for c in CANDIDATES if c != head_target)) if head_target else CANDIDATES
    for candidate in candidates:
        found = subprocess.run(["git", "-C", str(repo), "rev-parse", "--verify", "--quiet", f"{candidate}^0"],
                               capture_output=True, text=True, encoding="utf-8", errors="replace")
        if found.returncode == 0:
            return candidate
        if found.returncode != 1:
            detail = found.stderr.strip() or f"exit status {found.returncode}"
            raise ValueError(f"{repo}: Git could not resolve the base branch: {detail}")
    raise ValueError(f"no base branch found ({', '.join(CANDIDATES)}); fetch the upstream remote or pass --base")
