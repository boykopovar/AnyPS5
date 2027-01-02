import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


STAGING_FILE_LIMIT = 64 * 1024 * 1024
PRIORITY_FLAGS = getattr(subprocess, "ABOVE_NORMAL_PRIORITY_CLASS", 0)


def show(output, stream):
    if isinstance(output, bytes):
        output = output.decode("utf-8", "replace")
    print(output or "", end="", file=stream)


def run(command, cwd, env=None, before_exec=None):
    try:
        result = subprocess.run(
            command, cwd=cwd, env=env, preexec_fn=before_exec, capture_output=True,
            encoding="utf-8", errors="replace", timeout=25, creationflags=PRIORITY_FLAGS,
        )
    except subprocess.TimeoutExpired as error:
        show(error.stdout, sys.stdout)
        show(error.stderr, sys.stderr)
        raise
    show(result.stdout, sys.stdout)
    show(result.stderr, sys.stderr)
    return result


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def reject(result, code, message):
    require(result.returncode == code and message in result.stderr,
            f"expected exit {code} with {message!r}, got {result.returncode}")


def limit_staged_file():
    import resource
    import signal

    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (STAGING_FILE_LIMIT, STAGING_FILE_LIMIT))


def check_existing_root(tool, work):
    root = work / "existing-cache"
    root.mkdir()
    marker = root / "previous-data"
    marker.write_bytes(b"preserve this")
    result = run([tool, work / "unused.journal", root, "0", "0", "1"], work)
    reject(result, 1, "private cache root already exists")
    require(list(root.iterdir()) == [marker] and marker.read_bytes() == b"preserve this",
            "the pre-existing cache contents changed")


def check_cache_lifecycle(tool, fixture, work):
    env = {**os.environ, "MESA_SHADER_CACHE_DISABLE": "true"}
    producer_root = work / "fixture-cache"
    probe = run([fixture], work, env={
        **env, "ANYPS5_SHADER_CACHE_DIR": str(producer_root), "ANYPS5_NO_SHADER_CACHE": "0",
        "APS5_NO_PIPELINE_JOURNAL": "0", "APS5_PIPELINE_JOURNAL_THREADS": "1",
    })
    if probe.returncode == 77:
        return 77
    probe.check_returncode()
    fields, = (line.split()[2:] for line in probe.stdout.splitlines() if line.startswith("journal fixture "))
    abi, source, fingerprint = map(int, fields)
    source_path = work / "input.journal"
    root = work / "cache"
    command = [tool, source_path, root, "0", "0", "1"]
    magic = 0x4C4A5041
    unsupported_format = 0
    header = struct.pack("=4I2Q", magic, unsupported_format, abi, 0, source, fingerprint)
    wrong_device = struct.pack("=4I2Q", magic, unsupported_format, abi, 0, source, fingerprint ^ 1)

    source_path.write_bytes(wrong_device)
    reject(run(command, work, env=env), 1, "journal device fingerprint mismatch")
    require(not root.exists(), "fingerprint failure left the private cache behind")

    if sys.platform == "linux":
        with source_path.open("wb") as source_file:
            source_file.write(header)
            source_file.truncate(STAGING_FILE_LIMIT + 1)
        reject(run(command, work, env=env, before_exec=limit_staged_file), 1, "could not write staged journal")
        require(not root.exists(), "staging failure left the private cache behind")

    source_path.write_bytes(header)
    reject(run(command, work, env=env), 2, "replay failed or produced no useful pipelines")
    staged = list(root.rglob("pipelines*.journal"))
    require(len(staged) == 1 and staged[0].read_bytes() == header, "replay failure did not preserve the staged journal")
    require(not list(root.rglob("pipelines*.journal.tmp")), "a partial staged file remained")

    journal, = producer_root.rglob("pipelines*.journal")
    original = journal.read_bytes()
    success_root = work / "success-cache"
    result = run([tool, journal, success_root, "0", "1", "1"], work, env=env)
    result.check_returncode()
    summary, = (json.loads(line) for line in result.stdout.splitlines() if line.startswith('{"ok":'))
    require(summary["ok"] is True and summary["compute"] == 1 and summary["graphics"] == 0
            and summary["memory_refused"] == 0,
            f"expected one replayed compute pipeline, got {summary}")
    require(summary["loaded_recipes"] == 1 and summary["loaded_modules"] == 1,
            f"expected one recipe and its shader module, got {summary}")
    staged, = success_root.rglob("pipelines*.journal")
    require(staged.read_bytes() == original and journal.read_bytes() == original,
            "successful replay changed the journal contents")
    return 0


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("mode", choices=("existing-root", "cache-lifecycle"))
    parser.add_argument("fixture", type=Path)
    parser.add_argument("tool", type=Path)
    args = parser.parse_args()
    tool = args.tool.resolve()
    with tempfile.TemporaryDirectory(prefix="anyps5-journal-replay-") as temporary:
        work = Path(temporary)
        if args.mode == "existing-root":
            check_existing_root(tool, work)
            return 0
        return check_cache_lifecycle(tool, args.fixture.resolve(), work)


if __name__ == "__main__":
    raise SystemExit(main())
