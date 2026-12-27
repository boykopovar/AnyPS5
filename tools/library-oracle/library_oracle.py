import argparse
import hashlib
import http.client
import os
import re
import stat
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
PROSPER = "d44c89db977a162af271d986a8d1febbc31e702f"
SOURCE = f"https://raw.githubusercontent.com/mattias800/prosper/{PROSPER}/prosper/tests/data/console_oracle/{{}}.golden.tsv"
FAMILIES = {
    "agc": "776e875889a5c8469df54ea17e54f83563ea9bdc15c9de8bb9904be052624f8d",
    "agcbuild": "aa6cc7b818a1016c20732e4547cea8c12b0472aec681bcf11f8f9a3c897f7de3",
    "kernel": "f7f2786eab58e3ecdc4d0a063ae097799c37243a958296be903ef7c7e53828b2",
    "kernelx": "1900aee36800180e27610188a77fa5d3d73379be46905135d51263f4de0ee1a4",
    "libc": "3e0d7ee1528b3bd542a45043e3362160ffa6c039fbde8b7a5fab1eee526f7fb1",
    "nethttp": "fb116bca49642021d0a07c5344bf729b909ae06afe37ed2266d71eff0dce9a7b",
    "posix": "acaed43f5f1fc07be4dc3703dec7aa6984ae445445c3d045958a9ac74d0cc519",
    "rtc": "fd525ed88202eb4634d5608b031e72592a7f1fde0da1b0ceba2df65090ebf67d",
    "userservice": "c9f1b88cd1d113bc129dfdd62f3301f5a59ac820a8601ea64a74dfc89b39f21e",
}
KINDS = ("skip", "diff", "throw", "crash", "hang", "missing", "badspec")
FAULTS = {"hang": "crash"}
SKIPPED = 77
UNAVAILABLE = (urllib.error.URLError, http.client.HTTPException, TimeoutError, ConnectionError)


def cache_directory(environment):
    if environment.get("LIBRARY_ORACLE_CACHE"):
        return Path(environment["LIBRARY_ORACLE_CACHE"])
    xdg = environment.get("XDG_CACHE_HOME", "")
    root = Path(xdg) if xdg and Path(xdg).is_absolute() else Path.home() / ".cache"
    return root / "anyps5-library-oracle"


def cached(family, path):
    for _ in range(100):
        try:
            return hashlib.sha256(path.read_bytes()).hexdigest() == FAMILIES[family]
        except FileNotFoundError:
            return False
        except PermissionError:
            time.sleep(0.02)
    return False


def store(family, path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    output = tempfile.NamedTemporaryFile(dir=path.parent, prefix=f"{family}.", suffix=".part", delete=False)
    partial = Path(output.name)
    try:
        with output:
            output.write(data)
        try:
            partial.rename(path)
        except FileExistsError:
            if not cached(family, path):
                partial.replace(path)
    except OSError:
        if not cached(family, path):
            raise
    finally:
        partial.unlink(missing_ok=True)


def fetch(family, cache, opener=urllib.request.urlopen):
    path = cache / f"{family}-{FAMILIES[family][:12]}.golden.tsv"
    if cached(family, path):
        return path
    try:
        with opener(SOURCE.format(family), timeout=20) as response:
            data = response.read()
    except UNAVAILABLE as error:
        if cached(family, path):
            return path
        if path.is_file():
            raise SystemExit(f"{family}: {path} cannot be read or does not match the pinned digest, and could not be downloaded again: {error}") from error
        raise
    if hashlib.sha256(data).hexdigest() != FAMILIES[family]:
        raise SystemExit(f"{family}: the downloaded measurements do not match the pinned digest")
    store(family, path, data)
    return path


def load_known(path):
    known = {}
    if not path.is_file():
        return known
    for number, line in enumerate(path.read_text(encoding="utf-8-sig").splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        fields = line.split("\t")
        if len(fields) < 2 or fields[1] not in KINDS:
            raise SystemExit(f"{path}:{number}: expected 'id<TAB>kind<TAB>reason<TAB>values' with kind one of {', '.join(KINDS)}")
        known[fields[0]] = (*fields[1:4], "", "")[:3]
    return known


def different_values(detail):
    return " ".join(f"{field}={value}" for field, value in re.findall(r" (retn?|a\d+) console=\S+ anyps5=(\S+)", detail))


def is_known(entry, kind, detail):
    if entry is None or FAULTS.get(entry[0], entry[0]) != FAULTS.get(kind, kind):
        return False
    if kind != "diff":
        return True
    values = re.escape(entry[2]).replace(r"\*", r"\S*")
    return bool(values) and re.fullmatch(values, different_values(detail)) is not None


def known_rows(known, findings, ran_cases):
    rows = {key: value for key, value in known.items() if value[0] == "skip" or key not in ran_cases}
    for case, (kind, detail) in findings.items():
        entry = known.get(case)
        values = entry[2] if is_known(entry, kind, detail) else different_values(detail) if kind == "diff" else ""
        rows[case] = (kind, entry[1] if entry else "", values)
    return rows


def known_changes(known, findings, ran_cases):
    rows = known_rows(known, findings, ran_cases)
    old_ids, new_ids = set(known), set(rows)
    return dict(added=sorted(new_ids - old_ids), removed=sorted(old_ids - new_ids),
                modified=sorted(case for case in old_ids & new_ids if known[case] != rows[case]))


def write_known(path, known, findings, ran_cases):
    rows = known_rows(known, findings, ran_cases)
    lines = ["\t".join((case, *row)).rstrip("\t") for case, row in sorted(rows.items())]
    data = "".join(line + "\n" for line in lines).encode("utf-8")
    partial = None
    try:
        with tempfile.NamedTemporaryFile(mode="wb", dir=path.parent, prefix=f".{path.name}.", suffix=".tmp",
                                         delete=False) as output:
            partial = Path(output.name)
            output.write(data)
        if path.exists():
            partial.chmod(stat.S_IMODE(path.stat().st_mode))
        os.replace(partial, path)
    except OSError as error:
        raise OSError(f"could not update known findings at {path}: {error}") from error
    finally:
        if partial is not None:
            try:
                partial.unlink(missing_ok=True)
            except OSError as error:
                raise OSError(f"could not clean up temporary known findings for {path}: {error}") from error


def text(value):
    if value is None:
        return ""
    return value.decode("utf-8", "replace") if isinstance(value, bytes) else value


def positive_seconds(value):
    try:
        seconds = float(value)
    except ValueError:
        raise argparse.ArgumentTypeError("must be a positive number of seconds") from None
    if not 0 < seconds < float("inf"):
        raise argparse.ArgumentTypeError("must be a positive number of seconds")
    return seconds


def environment(modules):
    copy = dict(os.environ)
    for name in ("PATH", "LD_LIBRARY_PATH", "DYLD_LIBRARY_PATH"):
        copy[name] = os.pathsep.join(part for part in (str(modules), copy.get(name, "")) if part)
    return copy


def replay(binary, modules, golden, skip, timeout, run=subprocess.run):
    skipped = set(skip)
    failures = {}
    while True:
        command = [str(binary), str(modules)] + (["--skip", ",".join(sorted(skipped))] if skipped else []) + [str(golden)]
        hung = False
        try:
            done = run(command, capture_output=True, timeout=timeout, env=environment(modules))
            code, output, errors = done.returncode, text(done.stdout), text(done.stderr)
        except subprocess.TimeoutExpired as expired:
            code, output, errors, hung = None, text(expired.stdout), text(expired.stderr), True
        findings = dict(failures)
        summary = None
        for line in output.splitlines():
            fields = line.split("\t")
            if fields[0] in ("DIFF", "MISSING", "BADSPEC") and len(fields) > 2:
                detail = "\t".join(fields[2:])
                findings[fields[1]] = ("throw" if fields[0] == "DIFF" and " threw '" in detail else fields[0].lower(), detail)
            elif fields[0] == "SUMMARY":
                summary = " ".join(fields[1:])
        if not hung and code == 0 and summary is not None:
            return findings, summary
        started = [line.split("\t", 1)[1] for line in errors.splitlines() if line.startswith("RUN\t")]
        if not started or started[-1] in skipped:
            tail = errors.strip().splitlines()[-1:] or ["no output"]
            raise SystemExit(f"{golden}: the replay failed before reaching a case: {tail[0]}")
        thrown = [line.split("what():", 1)[1].strip() for line in errors.splitlines() if "what():" in line]
        if hung:
            failures[started[-1]] = ("hang", f"timed out after {timeout} s")
        elif thrown:
            failures[started[-1]] = ("throw", thrown[-1])
        else:
            failures[started[-1]] = ("crash", f"exit code {code}")
        skipped.add(started[-1])


def classify(known, findings, ran_cases):
    new, expected, stale = [], [], []
    for case, (kind, detail) in sorted(findings.items()):
        entry = known.get(case)
        note = f"{' '.join(filter(None, (entry[0], entry[2])))}: {entry[1]}" if entry else ""
        (expected if is_known(entry, kind, detail) else new).append((case, kind, detail, note))
    for case, (kind, reason, _) in sorted(known.items()):
        if kind != "skip" and case not in findings and case in ran_cases:
            stale.append((case, kind, reason))
    return new, expected, stale


def expected_transitions(known, findings):
    return [(case, known[case][0], kind) for case, (kind, detail) in sorted(findings.items())
            if case in known and known[case][0] != kind and is_known(known[case], kind, detail)]


def case_ids(golden):
    ids = set()
    for line in Path(golden).read_text(encoding="utf-8", errors="replace").splitlines():
        if line and not line.startswith("#"):
            ids.add(line.split("\t", 1)[0])
    return ids


def default_replay(build):
    for name in ("library_oracle_replay.exe", "library_oracle_replay"):
        found = sorted(build.rglob(name))
        if found:
            return found[0]
    raise SystemExit(f"no library_oracle_replay under {build}; build it with: cmake --build {build} --target library_oracle_replay")


def required_modules(binary, modules, run=subprocess.run):
    try:
        done = run([str(binary), "--required-modules", str(modules)], capture_output=True, timeout=60, env=environment(modules))
    except (OSError, subprocess.SubprocessError):
        return None
    if done.returncode != 0:
        return None
    rows = [line.split("\t") for line in text(done.stdout).splitlines()]
    names = {row[1].strip(): "" for row in rows if row[0] == "MODULE" and len(row) > 1}
    names.update({row[1]: row[2].strip() for row in rows if row[0] == "UNLOADABLE" and len(row) > 2 and row[1] in names})
    return names or None


def absent_modules(modules, names):
    return [name for name in names if not (Path(modules) / name).is_file()]


def module_warning(absent, modules):
    if not absent:
        return None
    return f"warning: {', '.join(absent)} is not in {modules}; a MISSING case that needs one of them is a build gap, not a missing export"


def load_warning(names, absent, modules):
    failures = [f"{name} ({reason})" for name, reason in names.items() if reason and name not in absent]
    if not failures:
        return None
    return f"warning: {', '.join(failures)} in {modules} does not load; a MISSING case that needs one of them is a load failure, not a missing export"


def missing_warning(binary, modules, findings, run=subprocess.run):
    if not any(kind == "missing" for kind, _ in findings.values()):
        return None
    names = required_modules(binary, modules, run=run) or {}
    absent = absent_modules(modules, names)
    return "\n".join(note for note in (module_warning(absent, modules), load_warning(names, absent, modules)) if note) or None


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="replay prosper's PS5 console measurements against the built AnyPS5 modules")
    parser.add_argument("families", nargs="*", metavar="FAMILY", help=f"measurement families to replay (default: all of {', '.join(sorted(FAMILIES))})")
    parser.add_argument("--build", type=Path, default=ROOT / "build")
    parser.add_argument("--modules", type=Path, help="directory of the unpatched modules (default: BUILD/core/libs/libs/unpatched)")
    parser.add_argument("--replay", type=Path, help="the library_oracle_replay executable (default: found under BUILD)")
    parser.add_argument("--known", type=Path, default=HERE / "known.tsv")
    parser.add_argument("--timeout", type=positive_seconds, default=60)
    parser.add_argument("--skip-offline", action="store_true", help=f"exit with {SKIPPED} when the measurements are not cached and cannot be downloaded")
    parser.add_argument("--preview-known", action="store_true", help="list known finding changes without writing them")
    parser.add_argument("--write-known", action="store_true", help="record every current finding in the known file, keeping existing reasons")
    args = parser.parse_args(argv)
    if args.preview_known and args.write_known:
        parser.error("--preview-known and --write-known cannot be used together")
    unknown = sorted(set(args.families) - set(FAMILIES))
    if unknown:
        parser.error(f"unknown families: {', '.join(unknown)}")
    families = args.families or sorted(FAMILIES)
    modules = args.modules or args.build / "core" / "libs" / "libs" / "unpatched"
    binary = args.replay or default_replay(args.build)
    if not binary.is_file():
        raise SystemExit(f"no library_oracle_replay at {binary}; build it with: cmake --build {args.build} --target library_oracle_replay")
    known = load_known(args.known)
    skip = {case for case, (kind, *_) in known.items() if kind == "skip"}
    cache = cache_directory(os.environ)
    findings, ran_cases, offline, idle = {}, set(), [], []
    for family in families:
        try:
            golden = fetch(family, cache)
        except UNAVAILABLE as error:
            if not args.skip_offline:
                raise
            print(f"skipped, the {family} measurements are not cached and could not be downloaded: {error}")
            offline.append(family)
            continue
        found, summary = replay(binary, modules, golden, skip, args.timeout)
        print(f"{family}: {summary}")
        if re.search(r"\bcompared 0\b", summary):
            idle.append(family)
        findings.update(found)
        ran_cases |= case_ids(golden) - skip
    if len(offline) == len(families):
        return SKIPPED
    note = missing_warning(binary, modules, findings)
    if note:
        print(note)
    if args.write_known and not idle:
        write_known(args.known, known, findings, ran_cases)
        print(f"wrote {len(findings)} findings to {args.known}")
        return SKIPPED if offline else 0
    if args.preview_known:
        if idle:
            print("Preview unavailable: no case was compared")
        else:
            changes = known_changes(known, findings, ran_cases)
            for change in ("added", "removed", "modified"):
                for case in changes[change]:
                    print(f"{change.upper()}\t{case}")
            if not any(changes.values()):
                print("No known finding changes")
    new, expected, stale = classify(known, findings, ran_cases)
    for case, old_kind, new_kind in expected_transitions(known, findings):
        print(f"TRANSITION\t{case}\t{old_kind} -> {new_kind}")
    for case, kind, detail, note in new:
        print(f"NEW {kind}\t{case}\t{detail}" + (f"\t(known as something else, {note})" if note else ""))
    for case, kind, reason in stale:
        print(f"NOW MATCHES\t{case}\t(known {kind}: {reason}); remove it from {args.known.name}")
    print(f"{len(expected)} known findings, {len(new)} new, {len(stale)} now matching")
    for family in idle:
        print(f"{family}: no case was compared")
    if new or idle:
        return 1
    return SKIPPED if offline else 0


if __name__ == "__main__":
    sys.exit(main())
