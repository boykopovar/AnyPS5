#!/usr/bin/env python3
import argparse
import hashlib
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import uuid
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
WORKFLOW = ROOT / ".github" / "workflows" / "build-linux.yml"
DEVICE = Path("/dev/udmabuf")
CACHE = "anyps5-linux-job-ccache"
PASSED, FAILED, NOT_TESTED = 0, 1, 2


class NotTested(Exception):
    pass


def output(*command, cwd=None):
    result = subprocess.run(command, cwd=cwd, capture_output=True, text=True, encoding="utf-8", errors="surrogateescape")
    if result.returncode:
        raise NotTested(f"{' '.join(map(str, command))}: {result.stderr.strip() or result.stdout.strip()}")
    return result.stdout.strip()


def wild(workflow):
    found = {name: re.search(rf"^\s*{name}: (\S+)$", workflow, re.MULTILINE) for name in ("WILD_VERSION", "WILD_SHA256")}
    missing = [name for name, match in found.items() if match is None]
    if missing:
        raise NotTested(f"{WORKFLOW}: no {' and '.join(missing)}")
    return {name: match[1] for name, match in found.items()}


def image(engine, rebuild):
    versions = wild(WORKFLOW.read_text(encoding="utf-8"))
    files = {"Dockerfile": (HERE / "Dockerfile").read_bytes(), "ci_lavapipe.sh": (ROOT / "tools" / "ci_lavapipe.sh").read_bytes()}
    digest = hashlib.sha256(json.dumps(versions, sort_keys=True).encode() + b"".join(files.values())).hexdigest()
    tag = f"anyps5-linux-job:{digest[:12]}"
    if not rebuild and subprocess.run([engine, "image", "inspect", tag], capture_output=True).returncode == 0:
        return tag
    print(f"building the image {tag}, about 5 minutes", flush=True)
    with tempfile.TemporaryDirectory() as folder:
        for name, content in files.items():
            (Path(folder) / name).write_bytes(content)
        command = [engine, "build", "--platform", "linux/amd64", "--tag", tag]
        command += ["--no-cache", "--pull"] if rebuild else []
        for name, value in versions.items():
            command += ["--build-arg", f"{name}={value}"]
        if subprocess.run([*command, folder]).returncode:
            raise NotTested("the image does not build")
    return tag


def stage(repo, commit, folder):
    copy = folder / "repo.git"
    source = output("git", "rev-parse", "--path-format=absolute", "--git-common-dir", cwd=repo)
    output("git", "init", "--quiet", "--bare", "--template=", str(copy))
    output("git", "fetch", "--quiet", "--no-tags", "--depth", "1", Path(source).as_uri(), f"{commit}:refs/heads/tested", cwd=copy)
    shutil.copyfile(HERE / "inside.py", folder / "inside.py")
    for path in [folder, *folder.rglob("*")]:
        path.chmod(0o755 if path.is_dir() else 0o644)


def device(engine):
    if not DEVICE.exists():
        raise NotTested(f"{DEVICE} does not exist and two tests need it; load it with: sudo modprobe udmabuf")
    if Path(engine).name != "podman":
        return ["--device", str(DEVICE), "--group-add", str(DEVICE.stat().st_gid)]
    if not os.access(DEVICE, os.R_OK | os.W_OK):
        raise NotTested(f"{DEVICE} is not open to this user and two tests need it; join the group that owns it, usually kvm")
    return ["--device", str(DEVICE), "--group-add", "keep-groups"]


def container(options, tag, name, commit, folder, devices):
    return [options.engine, "run", "--name", name, "--init", "--platform", "linux/amd64",
            "--cap-drop", "ALL", "--security-opt", "no-new-privileges", "--security-opt", "seccomp=unconfined", *devices,
            "--tmpfs", "/dev/shm:rw,nosuid,nodev,exec,mode=1777",
            "--volume", f"{folder}:/input:ro",
            "--volume", f"{CACHE}:/ccache{'' if options.save_cache else ':ro'}",
            tag, "python3", "/input/inside.py", commit, *(["--save-cache"] if options.save_cache else []),
            *(["--parallel", str(options.parallel)] if options.parallel else [])]


def test(options):
    repo = Path(options.repo).resolve()
    commit = output("git", "rev-parse", "--verify", f"{options.commit}^{{commit}}", cwd=repo)
    results = Path(options.output or f"linux-job-{commit[:12]}").resolve()
    if results.exists():
        raise NotTested(f"{results} already exists")
    results.parent.mkdir(parents=True, exist_ok=True)
    devices = device(options.engine)
    tag = image(options.engine, options.rebuild_image)
    name = f"anyps5-linux-job-{commit[:12]}-{uuid.uuid4().hex[:12]}"
    inputs = tempfile.TemporaryDirectory()
    try:
        stage(repo, commit, Path(inputs.name))
        status = subprocess.run(container(options, tag, name, commit, inputs.name, devices)).returncode
        copied = subprocess.run([options.engine, "cp", f"{name}:/work/results", str(results)], capture_output=True, text=True, encoding="utf-8", errors="replace")
    finally:
        subprocess.run([options.engine, "rm", "--force", "--volumes", name], capture_output=True)
        inputs.cleanup()
    if copied.returncode:
        raise NotTested(f"the container left no results (exit {status}): {copied.stderr.strip()}")
    print(f"logs: {results}")
    if not (results / "summary.json").exists():
        raise NotTested(f"the container stopped before its summary (exit {status})")
    return status if status in (PASSED, FAILED) else NOT_TESTED


def stop(*_):
    raise NotTested("stopped by SIGTERM")


def main(argv=None):
    parser = argparse.ArgumentParser(description="Build and test a commit in the setup of the linux job. Exits 0 when it passes, 1 when it fails and 2 when it could not be tested.")
    parser.add_argument("commit", nargs="?", default="HEAD", help="commit in the local repository; it does not have to be on GitHub")
    parser.add_argument("--repo", default=".", help="local repository that has the commit")
    parser.add_argument("--output", help="new directory for the logs, linux-job-<commit> by default")
    parser.add_argument("--engine", default="docker", help="docker or podman")
    parser.add_argument("--parallel", type=int, help="number of tests to run at once, all cores by default")
    parser.add_argument("--save-cache", action="store_true", help="also write the compiler cache; only for commits that are already on main")
    parser.add_argument("--rebuild-image", action="store_true", help="build the image again with current Ubuntu packages")
    options = parser.parse_args(argv)
    signal.signal(signal.SIGTERM, stop)
    try:
        return test(options)
    except (NotTested, OSError) as reason:
        print(f"not tested: {reason}", file=sys.stderr)
        return NOT_TESTED


if __name__ == "__main__":
    sys.exit(main())
