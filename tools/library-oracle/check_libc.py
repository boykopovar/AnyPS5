import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import library_oracle as oracle


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def compare(binary, modules, golden, run=subprocess.run):
    data = golden.read_bytes()
    fixture = hashlib.sha256(data).hexdigest()
    if fixture != oracle.FAMILIES["libc"]:
        raise SystemExit("libc measurements do not match the pinned digest")
    rows = [line.split("\t") for line in data.decode().splitlines() if line and not line.startswith("#")]
    ids = [row[0] for row in rows]
    if not ids or "" in ids or len(ids) != len(set(ids)):
        raise SystemExit("expected distinct libc case IDs")
    with tempfile.TemporaryDirectory() as directory:
        stage = Path(directory)
        case = stage / "case.tsv"
        command = [str(binary), str(stage), str(case)]
        env = oracle.environment(stage)
        case.write_bytes(data)
        missing = [f"MISSING\t{row[0]}\t{row[2]}" for row in rows]
        missing.append(f"SUMMARY\tcompared 0\tmismatched 0\tskipped {len(ids)}")
        control = run(command, capture_output=True, env=env, timeout=30)
        if control.returncode or control.stderr or oracle.text(control.stdout).splitlines() != missing:
            raise SystemExit("expected all libc cases to be missing without the unpatched module")
        module = stage / "libc.prx"
        shutil.copyfile(modules / module.name, module)
        if os.name == "nt":
            for name in ("libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll"):
                if (modules / name).is_file():
                    shutil.copyfile(modules / name, stage / name)
        result = dict(fixture=fixture, module=digest(module), replay=digest(binary), cases=[])
        for index, row in enumerate(rows):
            key = row[0]
            case.write_bytes(("\t".join(row) + "\n").encode())
            try:
                done = run(command, capture_output=True, env=env, timeout=30)
            except subprocess.TimeoutExpired as error:
                result["cases"].append(dict(id=key, outcome="timeout", exit=None,
                                            stdout=oracle.text(error.output).splitlines(),
                                            stderr=oracle.text(error.stderr).splitlines()))
                result["cases"].extend(dict(id=remaining[0], outcome="not_run", exit=None)
                                       for remaining in rows[index + 1:])
                break
            output = oracle.text(done.stdout).splitlines()
            errors = oracle.text(done.stderr).splitlines()
            record = dict(id=key, exit=done.returncode)
            if done.returncode == 0 and errors == ["RUN\t" + key] and output == ["SUMMARY\tcompared 1\tmismatched 0\tskipped 0"]:
                record["outcome"] = "passed"
            else:
                missing_case = not done.returncode and output and output[0].startswith(f"MISSING\t{key}\t")
                record.update(outcome="missing" if missing_case else "failed", stdout=output, stderr=errors)
            result["cases"].append(record)
        if digest(module) != result["module"] or digest(binary) != result["replay"]:
            raise SystemExit("libc module or replay changed during comparison")
        return result


def main():
    parser = argparse.ArgumentParser(description="Compare each pinned libc measurement once against unpatched libc.prx")
    parser.add_argument("--build", type=Path, default=oracle.ROOT / "build", help="single-configuration CMake build directory (e.g. Ninja)")
    args = parser.parse_args()
    modules = args.build / "core/libs/libs/unpatched"
    binary = args.build / "tools/library-oracle" / ("library_oracle_replay.exe" if os.name == "nt" else "library_oracle_replay")
    for path in (binary, modules / "libc.prx"):
        if not path.is_file():
            raise SystemExit(f"missing {path}. Build library_oracle_replay and libc in a single-configuration CMake build directory")
    try:
        golden = oracle.fetch("libc", oracle.cache_directory(os.environ))
        result = compare(binary, modules, golden)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise SystemExit(str(error)) from error
    print(json.dumps(result))
    return int(any(case["outcome"] != "passed" for case in result["cases"]))


if __name__ == "__main__":
    sys.exit(main())
