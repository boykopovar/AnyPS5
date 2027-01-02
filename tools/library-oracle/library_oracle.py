import argparse
import hashlib
import http.client
import os
import re
import subprocess
import sys
import tempfile
import threading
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
LOCAL = {family: HERE / f"{family}.golden.tsv" for family in ("agcargs", "agccmd")}
KINDS = ("skip", "diff", "throw", "crash", "hang", "missing", "badspec")
FAULTS = {"hang": "crash"}
SKIPPED = 77
RETRY_DELAYS = (2, 5, 10, 20)
UNAVAILABLE = (urllib.error.URLError, http.client.HTTPException, TimeoutError, ConnectionError)


class CacheMiss(Exception):
    pass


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


def continuous_integration():
    return os.environ.get("CI") == "true"


def download(url, opener):
    for delay in (*(RETRY_DELAYS if continuous_integration() else ()), None):
        try:
            with opener(url, timeout=12) as response:
                return response.read()
        except UNAVAILABLE:
            if delay is None:
                raise
            time.sleep(delay)


def fetch(family, cache, opener=urllib.request.urlopen, *, cache_only=False):
    if family in LOCAL:
        return LOCAL[family]
    path = cache / f"{family}-{FAMILIES[family][:12]}.golden.tsv"
    if not cache_only and cached(family, path):
        return path
    if cache_only:
        try:
            data = path.read_bytes()
        except FileNotFoundError:
            raise CacheMiss(str(path)) from None
        except OSError as error:
            raise SystemExit(f"{family}: cached measurements at {path} are unreadable: {error}") from None
        if hashlib.sha256(data).hexdigest() != FAMILIES[family]:
            raise SystemExit(f"{family}: cached measurements at {path} do not match the pinned digest")
        return path
    try:
        data = download(SOURCE.format(family), opener)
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
    return " ".join(f"{field}={value}" for field, value in re.findall(r" (retn?|errno|a\d+) console=\S+ anyps5=(\S+)", detail))


def is_known(entry, kind, detail):
    if entry is None or FAULTS.get(entry[0], entry[0]) != FAULTS.get(kind, kind):
        return False
    if kind != "diff":
        return True
    values = re.escape(entry[2]).replace(r"\*", r"\S*")
    return bool(values) and re.fullmatch(values, different_values(detail)) is not None


def write_known(path, known, findings, ran_cases):
    rows = {key: value for key, value in known.items() if value[0] == "skip" or key not in ran_cases}
    for case, (kind, detail) in findings.items():
        entry = known.get(case)
        values = entry[2] if is_known(entry, kind, detail) else different_values(detail) if kind == "diff" else ""
        rows[case] = (kind, entry[1] if entry else "", values)
    lines = ["\t".join((case, *row)).rstrip("\t") for case, row in sorted(rows.items())]
    with path.open("w", encoding="utf-8", newline="\n") as output:
        output.write("".join(line + "\n" for line in lines))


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
    if seconds > threading.TIMEOUT_MAX:
        raise argparse.ArgumentTypeError(f"must be no greater than {threading.TIMEOUT_MAX:g} seconds on this platform")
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
        except OverflowError:
            raise SystemExit(f"{golden}: timeout {timeout:g} s cannot be represented by subprocess on this platform") from None
        findings = dict(failures)
        lines = output.splitlines()
        summary_lines = []
        diff_count = 0
        malformed_diffs = []
        for line in lines:
            fields = line.split("\t")
            if fields[0] == "DIFF":
                diff_count += 1
                if len(fields) <= 2:
                    malformed_diffs.append(line)
            if fields[0] in ("DIFF", "MISSING", "BADSPEC") and len(fields) > 2:
                detail = "\t".join(fields[2:])
                findings[fields[1]] = ("throw" if fields[0] == "DIFF" and " threw '" in detail else fields[0].lower(), detail)
            if fields[0] == "SUMMARY":
                summary_lines.append(line)
        if not hung and code == 0:
            if len(summary_lines) != 1 or not lines or lines[-1] != summary_lines[0]:
                raise SystemExit(f"{golden}: replay must end with exactly one SUMMARY record")
            summary = re.fullmatch(r"SUMMARY\tcompared ([0-9]+)\tmismatched ([0-9]+)\tskipped ([0-9]+)",
                                   summary_lines[0])
            if summary is None:
                raise SystemExit(f"{golden}: malformed replay SUMMARY record")
            compared, mismatched, _ = map(int, summary.groups())
            if malformed_diffs:
                raise SystemExit(f"{golden}: malformed DIFF record: {malformed_diffs[0]}")
            if mismatched > compared:
                raise SystemExit(f"{golden}: replay SUMMARY mismatched count {mismatched} exceeds compared count {compared}")
            if mismatched != diff_count:
                raise SystemExit(f"{golden}: replay SUMMARY reports {mismatched} mismatches but emitted {diff_count} DIFF records")
            return findings, " ".join(summary_lines[0].split("\t")[1:])
        error_lines = errors.splitlines()
        run_markers = [(index, line.split("\t", 1)[1]) for index, line in enumerate(error_lines) if line.startswith("RUN\t")]
        started = [case for _, case in run_markers]
        if not started or started[-1] in skipped:
            tail = errors.strip().splitlines()[-1:] or ["no output"]
            raise SystemExit(f"{golden}: the replay failed before reaching a case: {tail[0]}")
        active_errors = error_lines[run_markers[-1][0] + 1:]
        thrown = [line.split("what():", 1)[1].strip() for line in active_errors if "what():" in line]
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


def case_ids(golden):
    ids = set()
    for line in Path(golden).read_text(encoding="utf-8", errors="replace").splitlines():
        if line and not line.startswith("#"):
            ids.add(line.split("\t", 1)[0])
    return ids


def default_replay(build):
    native_name = "library_oracle_replay.exe" if sys.platform == "win32" else "library_oracle_replay"
    other_name = "library_oracle_replay" if sys.platform == "win32" else "library_oracle_replay.exe"
    native = sorted(path for path in build.rglob(native_name) if path.is_file())
    found = native or sorted(path for path in build.rglob(other_name) if path.is_file())
    if len(found) == 1:
        return found[0]
    if found:
        paths = "\n  ".join(str(path) for path in found)
        raise SystemExit(f"multiple library_oracle_replay candidates under {build}:\n  {paths}\npass --replay to select one")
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


def reject_duplicate_families(families, parser):
    duplicates = sorted({family for family in families if families.count(family) > 1})
    if duplicates:
        parser.error(f"duplicate families: {', '.join(duplicates)}")


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="replay PS5 console measurements against the built AnyPS5 modules")
    parser.add_argument("families", nargs="*", metavar="FAMILY", help=f"measurement families to replay (default: all of {', '.join(sorted({*FAMILIES, *LOCAL}))})")
    parser.add_argument("--build", type=Path, default=ROOT / "build")
    parser.add_argument("--modules", type=Path, help="directory of the unpatched modules (default: BUILD/core/libs/libs/unpatched)")
    parser.add_argument("--replay", type=Path, help="the library_oracle_replay executable (default: found under BUILD)")
    parser.add_argument("--known", type=Path, default=HERE / "known.tsv")
    parser.add_argument("--timeout", type=positive_seconds, default=60)
    parser.add_argument("--skip-offline", action="store_true", help=f"exit with {SKIPPED} when the measurements are not cached and cannot be downloaded, except when CI=true")
    parser.add_argument("--cache-only", action="store_true", help="use validated cached measurements without downloading missing families")
    parser.add_argument("--write-known", action="store_true", help="record every current finding in the known file, keeping existing reasons")
    args = parser.parse_args(argv)
    unknown = sorted(set(args.families) - {*FAMILIES, *LOCAL})
    if unknown:
        parser.error(f"unknown families: {', '.join(unknown)}")
    families = args.families or sorted({*FAMILIES, *LOCAL})
    modules = args.modules or args.build / "core" / "libs" / "libs" / "unpatched"
    binary = args.replay or default_replay(args.build)
    if not binary.is_file():
        raise SystemExit(f"no library_oracle_replay at {binary}; build it with: cmake --build {args.build} --target library_oracle_replay")
    reject_duplicate_families(args.families, parser)
    known = load_known(args.known)
    skip = {case for case, (kind, *_) in known.items() if kind == "skip"}
    cache = cache_directory(os.environ)
    findings, finding_families, ran_cases, offline, idle = {}, {}, set(), [], []
    for family in families:
        try:
            golden = fetch(family, cache, cache_only=True) if args.cache_only else fetch(family, cache)
        except CacheMiss as error:
            print(f"{family}: unrun, cache-only input is missing: {error}")
            offline.append(family)
            continue
        except UNAVAILABLE as error:
            if not args.skip_offline or continuous_integration():
                raise
            print(f"skipped, the {family} measurements are not cached and could not be downloaded: {error}")
            offline.append(family)
            continue
        found, summary = replay(binary, modules, golden, skip, args.timeout)
        print(f"{family}: {summary}")
        if re.search(r"\bcompared 0\b", summary):
            idle.append(family)
        for case, finding in found.items():
            if case in findings and findings[case] != finding:
                previous = finding_families[case][0]
                raise SystemExit(f"case {case} has incompatible findings in {previous} and {family}; known findings were not updated")
            findings[case] = finding
            finding_families.setdefault(case, []).append(family)
        ran_cases |= case_ids(golden) - skip
    if len(offline) == len(families):
        return SKIPPED
    note = missing_warning(binary, modules, findings)
    if note:
        print(note)
    unread = sorted(case for case, (kind, _) in findings.items() if kind == "badspec")
    if args.write_known and unread:
        print(f"nothing written: {binary} cannot read the arguments of {len(unread)} calls, the first is {unread[0]}; build library_oracle_replay again")
        return 1
    if args.write_known and not idle:
        write_known(args.known, known, findings, ran_cases)
        print(f"wrote {len(findings)} findings to {args.known}")
        return SKIPPED if offline else 0
    new, expected, stale = classify(known, findings, ran_cases)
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
