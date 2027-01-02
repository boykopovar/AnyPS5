import argparse
import collections
import contextlib
import errno
import functools
import hashlib
import io
import json
import math
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
import time
import xml.etree.ElementTree as ET


FORCED = {"ANYPS5_REQUIRE_VULKAN": "1", "ANYPS5_NO_SHADER_CACHE": "1",
          "VK_INSTANCE_LAYERS": "VK_LAYER_KHRONOS_validation", "VK_LOADER_DEBUG": "layer"}
PUBLIC_ENV = ("ANYPS5_GPU", "ANYPS5_GPU_INDEX", "VK_ICD_FILENAMES", "VK_DRIVER_FILES", "VK_LAYER_PATH")
DIAGNOSTIC = re.compile(r"\b(VUID-[A-Za-z0-9_-]+|SYNC-HAZARD-[A-Za-z0-9_-]+)")
VALIDATION_ID = re.compile(
    r"Validation (?:Error|(?:Performance )?Warning):\s*\[\s*([^]\r\n]+?)\s*\]"
    rf"|{DIAGNOSTIC.pattern}\s*\((?:ERROR|WARNING)\s*/")
MISSING_LAYER = "was not found but was requested by env var VK_INSTANCE_LAYERS"
INSERTED_LAYER = 'Insert instance layer "VK_LAYER_KHRONOS_validation"'
DRAIN_SECONDS = 10

if os.name == "nt":
    import ctypes
    from ctypes import wintypes

    class ThreadEntry(ctypes.Structure):
        _fields_ = [("size", wintypes.DWORD), ("usage", wintypes.DWORD), ("thread", wintypes.DWORD),
                    ("owner", wintypes.DWORD), ("base_priority", wintypes.LONG), ("delta_priority", wintypes.LONG),
                    ("flags", wintypes.DWORD)]

    class Limits(ctypes.Structure):
        _fields_ = [("user_process", ctypes.c_int64), ("user_job", ctypes.c_int64), ("flags", wintypes.DWORD),
                    ("min_ws", ctypes.c_size_t), ("max_ws", ctypes.c_size_t), ("active_limit", wintypes.DWORD),
                    ("affinity", ctypes.c_size_t), ("priority", wintypes.DWORD), ("scheduling", wintypes.DWORD),
                    ("io", ctypes.c_uint64 * 6), ("memory", ctypes.c_size_t * 4)]

    class Accounting(ctypes.Structure):
        _fields_ = [("user", ctypes.c_int64), ("kernel", ctypes.c_int64), ("period_user", ctypes.c_int64),
                    ("period_kernel", ctypes.c_int64), ("faults", wintypes.DWORD), ("total", wintypes.DWORD),
                    ("active", wintypes.DWORD), ("terminated", wintypes.DWORD)]

    KERNEL32 = ctypes.WinDLL("kernel32", use_last_error=True)
    for name, restype, *argtypes in (
            ("CreateJobObjectW", wintypes.HANDLE, wintypes.LPVOID, wintypes.LPCWSTR),
            ("SetInformationJobObject", wintypes.BOOL, wintypes.HANDLE, ctypes.c_int, wintypes.LPVOID, wintypes.DWORD),
            ("QueryInformationJobObject", wintypes.BOOL, wintypes.HANDLE, ctypes.c_int, wintypes.LPVOID, wintypes.DWORD,
             ctypes.POINTER(wintypes.DWORD)),
            ("GetCurrentProcess", wintypes.HANDLE),
            ("OpenProcess", wintypes.HANDLE, wintypes.DWORD, wintypes.BOOL, wintypes.DWORD),
            ("AssignProcessToJobObject", wintypes.BOOL, wintypes.HANDLE, wintypes.HANDLE),
            ("CreateToolhelp32Snapshot", wintypes.HANDLE, wintypes.DWORD, wintypes.DWORD),
            ("Thread32First", wintypes.BOOL, wintypes.HANDLE, ctypes.POINTER(ThreadEntry)),
            ("Thread32Next", wintypes.BOOL, wintypes.HANDLE, ctypes.POINTER(ThreadEntry)),
            ("OpenThread", wintypes.HANDLE, wintypes.DWORD, wintypes.BOOL, wintypes.DWORD),
            ("ResumeThread", wintypes.DWORD, wintypes.HANDLE),
            ("TerminateJobObject", wintypes.BOOL, wintypes.HANDLE, wintypes.UINT),
            ("CloseHandle", wintypes.BOOL, wintypes.HANDLE)):
        getattr(KERNEL32, name).restype, getattr(KERNEL32, name).argtypes = restype, argtypes
    CREATE_SUSPENDED, TH32CS_SNAPTHREAD, THREAD_SUSPEND_RESUME = 0x4, 0x4, 0x2
    KILL_ON_JOB_CLOSE, LIMITS, ACCOUNTING = 0x2000, 9, 1
    PROCESS_SET_QUOTA_AND_TERMINATE = 0x0101
    INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value


class GateError(Exception):
    pass


def positive(value):
    number = float(value)
    if not math.isfinite(number) or number <= 0:
        raise argparse.ArgumentTypeError("must be finite and positive")
    return number


def git(source, *arguments):
    return subprocess.run(["git", "-C", str(source), *arguments], capture_output=True,
                          text=True, encoding="utf-8", check=True).stdout.removesuffix("\n")


def identity(source, expected):
    if not re.fullmatch(r"[0-9a-f]{40}", expected):
        raise GateError("expected a full lowercase Git commit ID")
    root = Path(git(source, "rev-parse", "--show-toplevel"))
    if os.name == "nt" and not root.is_dir():
        root = source / git(source, "rev-parse", "--show-cdup")
    if root.resolve() != source:
        raise GateError(f"{source}: must be a source worktree root")
    if git(source, "rev-parse", "HEAD") != expected:
        raise GateError(f"{source}: HEAD differs from {expected}")
    if git(source, "status", "--porcelain", "--untracked-files=normal"):
        raise GateError(f"{source}: source worktree is dirty")
    return {"source": str(source), "commit": expected}


def win32(name, *arguments, failed=(None, 0)):
    result = getattr(KERNEL32, name)(*arguments)
    if result in failed:
        raise ctypes.WinError(ctypes.get_last_error())
    return result


def close(handle):
    if handle:
        KERNEL32.CloseHandle(handle)


def new_job():
    job = win32("CreateJobObjectW", None, None)
    try:
        limits = Limits(flags=KILL_ON_JOB_CLOSE)
        win32("SetInformationJobObject", job, LIMITS, ctypes.byref(limits), ctypes.sizeof(limits))
        return job
    except BaseException:
        close(job)
        raise


@functools.lru_cache(maxsize=None)
def guard():
    job = new_job()
    try:
        win32("AssignProcessToJobObject", job, KERNEL32.GetCurrentProcess())
        return job
    except BaseException:
        close(job)
        raise


def contain(pid, prepare=None):
    job = new_job()
    try:
        if prepare is not None:
            prepare(job)
        process = win32("OpenProcess", PROCESS_SET_QUOTA_AND_TERMINATE, False, pid)
        try:
            win32("AssignProcessToJobObject", job, process)
        finally:
            close(process)
        snapshot = win32("CreateToolhelp32Snapshot", TH32CS_SNAPTHREAD, 0, failed=(INVALID_HANDLE_VALUE,))
        resumed = 0
        try:
            entry = ThreadEntry(ctypes.sizeof(ThreadEntry))
            more = KERNEL32.Thread32First(snapshot, ctypes.byref(entry))
            while more:
                if entry.owner == pid:
                    thread = win32("OpenThread", THREAD_SUSPEND_RESUME, False, entry.thread)
                    try:
                        count = win32("ResumeThread", thread, failed=(0xFFFFFFFF,))
                        if count != 1:
                            raise GateError(f"process {pid}: initial thread had unexpected suspend count {count}")
                        resumed += 1
                    finally:
                        close(thread)
                more = KERNEL32.Thread32Next(snapshot, ctypes.byref(entry))
        finally:
            close(snapshot)
        if not resumed:
            raise GateError(f"process {pid}: no thread to resume after joining the job")
        return job
    except BaseException:
        KERNEL32.TerminateJobObject(job, 1)
        close(job)
        raise


def wait_in_slices(process, timeout):
    deadline = time.monotonic() + timeout
    while True:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise subprocess.TimeoutExpired(process.args, timeout)
        try:
            return process.wait(timeout=min(remaining, 0.25))
        except subprocess.TimeoutExpired:
            pass


def drain(job, process, strict):
    deadline = time.monotonic() + DRAIN_SECONDS
    accounting = Accounting()
    try:
        with contextlib.nullcontext() if strict else contextlib.suppress(OSError):
            win32("TerminateJobObject", job, 1)
            while True:
                win32("QueryInformationJobObject", job, ACCOUNTING, ctypes.byref(accounting),
                      ctypes.sizeof(accounting), None)
                if not accounting.active or time.monotonic() >= deadline:
                    break
                time.sleep(0.02)
    finally:
        close(job)
    with contextlib.suppress(subprocess.TimeoutExpired):
        process.wait(timeout=max(0.0, deadline - time.monotonic()))
    if strict and (accounting.active or process.returncode is None):
        raise GateError(f"command job still has {accounting.active or 1} active process(es) that survived job termination")


def run_in_job(command, log, environment, timeout):
    guard()
    with log.open("w", encoding="utf-8") as output:
        process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=output, stderr=subprocess.STDOUT,
                                   env=environment, creationflags=CREATE_SUSPENDED)
        try:
            job = contain(process.pid)
        except BaseException:
            with contextlib.suppress(OSError):
                process.kill()
            with contextlib.suppress(subprocess.TimeoutExpired):
                process.wait(timeout=DRAIN_SECONDS)
            raise
        try:
            code = wait_in_slices(process, timeout)
        except BaseException:
            drain(job, process, strict=False)
            raise
        drain(job, process, strict=True)
        return code


def kill_group(process):
    deadline = time.monotonic() + DRAIN_SECONDS
    try:
        os.killpg(process.pid, signal.SIGKILL)
        return
    except ProcessLookupError:
        return
    except PermissionError:
        if sys.platform != "darwin":
            raise
    with contextlib.suppress(OSError):
        process.kill()
    with contextlib.suppress(subprocess.TimeoutExpired):
        process.wait(timeout=max(0.0, deadline - time.monotonic()))
    while True:
        try:
            os.killpg(process.pid, 0)
        except ProcessLookupError:
            return
        except PermissionError:
            pass
        if time.monotonic() >= deadline:
            raise GateError("command process group remains after termination")
        time.sleep(0.02)


def run(command, log, environment, timeout):
    if os.name == "nt":
        return run_in_job(command, log, environment, timeout)
    with log.open("w", encoding="utf-8") as output:
        process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=output, stderr=subprocess.STDOUT,
                                   env=environment, start_new_session=True)
        try:
            return process.wait(timeout=timeout)
        finally:
            kill_group(process)
            process.wait()


def cache_values(build):
    result = {}
    cache = build / "CMakeCache.txt"
    try:
        lines = cache.read_text(encoding="utf-8-sig").splitlines()
    except UnicodeDecodeError as error:
        raise ValueError(f"{cache}: {error}") from error
    for line in lines:
        match = re.match(r"([^#/:][^:]*):[A-Z]+=(.*)", line)
        if match:
            result[match[1]] = match[2]
    return result


def artifact_hashes(build, tests, runtime):
    paths = set()
    for test in tests:
        command = test.get("command") or []
        working = next((Path(prop["value"]) for prop in test.get("properties", [])
                        if prop["name"] == "WORKING_DIRECTORY"), Path("."))
        if not working.is_absolute():
            working = build / working
        if not command or not (working / command[0]).is_file():
            raise GateError(f"{test['name']}: selected command is not an existing executable")
        for argument in command:
            value = argument.partition("=")[2] if argument.startswith("-D") else argument
            path = Path(value)
            if not path.is_absolute():
                path = working / path
            if path.is_file():
                paths.add(path.resolve())
    visited = set()
    for relative in runtime:
        path = (build / relative).resolve()
        if not path.is_relative_to(build) or not path.exists():
            raise GateError(f"runtime path must exist inside the build: {relative}")
        if not path.is_dir():
            paths.add(path)
            continue
        pending = [path]
        while pending:
            directory = pending.pop()
            if directory in visited:
                continue
            visited.add(directory)
            for entry in directory.iterdir():
                resolved = entry.resolve()
                if not resolved.is_relative_to(build):
                    raise GateError(f"runtime path resolves outside the build: {entry}")
                if resolved.is_dir():
                    pending.append(resolved)
                elif resolved.is_file():
                    paths.add(resolved)
    hashes = {}
    for path in sorted(paths):
        digest = hashlib.sha256()
        with path.open("rb") as source:
            while block := source.read(1024 * 1024):
                digest.update(block)
        hashes[str(path)] = digest.hexdigest()
    return hashes


def check_timeouts(tests, limit):
    for test in tests:
        for prop in test.get("properties", []):
            if prop["name"] == "TIMEOUT_AFTER_MATCH":
                raise GateError(f"{test['name']}: TIMEOUT_AFTER_MATCH can restart the requested test timeout")
            if prop["name"] == "TIMEOUT":
                value = prop["value"]
                if type(value) not in (int, float) or not 0 < value <= limit or not math.isfinite(value):
                    raise GateError(f"{test['name']}: TIMEOUT must be positive and at most {limit} seconds")


def parse_report(path, expected):
    root = ET.parse(path).getroot()
    if root.tag not in ("testsuite", "testsuites"):
        raise GateError(f"{path}: expected JUnit testsuite or testsuites")
    results, problems = {}, []
    for case in root.iter("testcase"):
        name = case.get("name")
        if not name or name in results:
            raise GateError(f"{path}: missing or duplicate testcase name")
        messages = collections.Counter()
        missing = []
        inserted = False
        for channel in ("system-out", "system-err"):
            for line in (case.findtext(channel) or "").splitlines():
                if match := VALIDATION_ID.search(line):
                    diagnostic = (match.group(1) or match.group(2)).strip()
                    if diagnostic:
                        messages[diagnostic] += 1
                if MISSING_LAYER in line:
                    missing.append(line)
                inserted = inserted or INSERTED_LAYER in line
        failed = (case.find("failure") is not None or case.find("error") is not None
                  or case.find("skipped") is not None or case.get("status", "run") != "run")
        if failed or missing or not inserted:
            problems.append(name)
        results[name] = {"diagnostics": dict(messages), "missing_layers": missing, "layer_inserted": inserted,
                         "failed_or_skipped": failed}
    if set(results) != set(expected):
        problems.append("test coverage differs: missing=" + repr(sorted(set(expected) - set(results)))
                        + " extra=" + repr(sorted(set(results) - set(expected))))
    return results, problems


def compare(iterations):
    counts = {name: collections.defaultdict(collections.Counter) for name in ("baseline", "candidate")}
    problems = []
    for iteration in iterations:
        if iteration["returncode"] or iteration["problems"]:
            problems.append({"side": iteration["side"], "iteration": iteration["iteration"],
                             "returncode": iteration["returncode"], "problems": iteration["problems"]})
        for test, result in iteration["tests"].items():
            counts[iteration["side"]][test].update(result["diagnostics"])
    new = {test: sorted(set(messages) - set(counts["baseline"][test]))
           for test, messages in counts["candidate"].items()
           if set(messages) - set(counts["baseline"][test])}
    return {"counts": {side: {test: dict(messages) for test, messages in tests.items()}
                       for side, tests in counts.items()}, "new_diagnostics": new, "problems": problems,
            "exit_code": int(bool(new or problems))}


def save(output, report):
    (output / "report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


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
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="Build and repeatedly compare focused Vulkan CTests on two pinned clean worktrees")
    parser.add_argument("--baseline", nargs=2, required=True, metavar=("SOURCE", "COMMIT"))
    parser.add_argument("--candidate", nargs=2, required=True, metavar=("SOURCE", "COMMIT"))
    parser.add_argument("--output", type=Path, required=True, help="new directory outside both source worktrees")
    parser.add_argument("--target", action="append", required=True, help="explicit CMake build target; repeat as needed")
    parser.add_argument("--tests", required=True, help="CTest regular expression; both builds must select the same nonempty test-name set")
    parser.add_argument("--gpu", required=True, help="expected ANYPS5_GPU selection; this is not independent hardware verification")
    parser.add_argument("--repeat", type=int, default=2)
    parser.add_argument("--timeout", type=positive, default=600, help="outer timeout per configure/build/CTest command")
    parser.add_argument("--test-timeout", type=positive, default=30)
    parser.add_argument("--cmake-arg", action="append", default=[], help="shared -D cache definition, passed as --cmake-arg=-DNAME=VALUE")
    parser.add_argument("--runtime", action="append", default=[], help="build-relative runtime file/directory to hash before and after tests")
    parser.add_argument("--cmake", default="cmake")
    parser.add_argument("--ctest", default="ctest")
    if os.name not in ("posix", "nt") or sys.platform in ("cygwin", "msys"):
        parser.error("use native Windows Python or a POSIX host; Cygwin and MSYS Python cannot contain native Windows processes")
    args = parser.parse_args(argv)
    if args.repeat <= 0:
        parser.error("--repeat must be positive")
    if args.test_timeout > 30:
        parser.error("--test-timeout must be at most 30 seconds")
    if any(not re.fullmatch(r"-D[A-Za-z_][A-Za-z0-9_]*(?::[A-Z]+)?=.*", value) for value in args.cmake_arg):
        parser.error("--cmake-arg accepts only -D cache definitions")
    report = {"status": "incomplete", "iterations": [], "builds": {},
              "limits": "GPU selection is requested, not independently verified. Only selected command files and explicit --runtime paths are hashed; other dynamic dependencies are not inventoried."}
    created = False
    try:
        output = args.output.resolve()
        sources = {side: (Path(values[0]).resolve(), values[1])
                   for side, values in (("baseline", args.baseline), ("candidate", args.candidate))}
        for source, expected in sources.values():
            identity(source, expected)
            if output.is_relative_to(source) or source.is_relative_to(output):
                raise GateError("output and source worktrees must be separate trees")
        output.mkdir(parents=True, exist_ok=False)
        created = True
        environment = {**os.environ, **FORCED, "ANYPS5_GPU": args.gpu}
        report["environment"] = {key: environment[key] for key in (*FORCED, *PUBLIC_ENV) if key in environment}
        report["options"] = {"targets": args.target, "tests": args.tests, "repeat": args.repeat,
                             "cmake_args": args.cmake_arg, "runtime": args.runtime}
        listings, hashes, contexts = {}, {}, {}
        for side, (source, expected) in sources.items():
            directory = output / side
            directory.mkdir()
            build = directory / "build"
            commands = [[args.cmake, "-S", str(source), "-B", str(build), "-G", "Ninja",
                         *args.cmake_arg, "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_TESTING=ON"],
                        [args.cmake, "--build", str(build), "--target", *args.target]]
            record = report["builds"][side] = {**identity(source, expected), "commands": commands}
            save(output, report)
            for index, command in enumerate(commands):
                if run(command, directory / f"build-{index}.log", environment, args.timeout):
                    raise GateError(f"{side}: configure/build failed; see retained log")
            cache = cache_values(build)
            if Path(cache["CMAKE_HOME_DIRECTORY"]).resolve() != source:
                raise GateError(f"{side}: CMake source attribution differs")
            contexts[side] = {key: value for key, value in cache.items()
                              if key in ("CMAKE_GENERATOR", "CMAKE_BUILD_TYPE")
                              or re.fullmatch(r"CMAKE_(?:C|CXX)_COMPILER|CMAKE_(?:C|CXX|EXE_LINKER|SHARED_LINKER)_FLAGS(?:_RELEASE)?", key)}
            record["configuration"] = contexts[side]
            record["compiler_metadata"] = {}
            for path in (build / "CMakeFiles").glob("*/CMake*Compiler.cmake"):
                metadata = path.read_text(encoding="utf-8")
                record["compiler_metadata"][str(path.relative_to(build))] = re.findall(
                    r'set\((CMAKE_(?:C|CXX)_COMPILER_(?:ID|VERSION)) "([^"]*)"\)', metadata)
                contexts[side].update(record["compiler_metadata"][str(path.relative_to(build))])
            listing = directory / "tests.json"
            if run([args.ctest, "--test-dir", str(build), "-R", args.tests, "--show-only=json-v1"],
                   listing, environment, args.timeout):
                raise GateError(f"{side}: cannot list selected tests")
            tests = json.loads(listing.read_text(encoding="utf-8"))["tests"]
            names = [test["name"] for test in tests]
            if not names or len(names) != len(set(names)):
                raise GateError(f"{side}: expected nonempty unique test names")
            check_timeouts(tests, args.test_timeout)
            for test in tests:
                for prop in test.get("properties", []):
                    if prop["name"] in ("ENVIRONMENT", "ENVIRONMENT_MODIFICATION"):
                        for setting in prop["value"]:
                            key, _, value = setting.partition("=")
                            if os.name == "nt":
                                key = key.upper()
                            if key in (*FORCED, *PUBLIC_ENV) and (prop["name"] == "ENVIRONMENT_MODIFICATION" or value != environment.get(key)):
                                raise GateError(f"{test['name']}: test property overrides required environment {key}")
            listings[side] = tests
            record["tests"] = tests
            hashes[side] = artifact_hashes(build, tests, args.runtime)
            record["artifact_sha256"] = hashes[side]
            identity(source, expected)
        if contexts["baseline"] != contexts["candidate"]:
            raise GateError("compiler/build configuration differs between the two builds")
        names = {test["name"] for test in listings["baseline"]}
        if names != {test["name"] for test in listings["candidate"]}:
            raise GateError("selected test-name sets differ between builds")
        for iteration in range(1, args.repeat + 1):
            for side in (("baseline", "candidate") if iteration % 2 else ("candidate", "baseline")):
                directory = output / side
                junit = directory / f"iteration-{iteration}.xml"
                command = [args.ctest, "--test-dir", str(directory / "build"), "-R", args.tests, "-V", "--parallel", "1",
                           "--test-output-size-passed", "0", "--test-output-size-failed", "0",
                           "--timeout", str(args.test_timeout), "--output-junit", str(junit)]
                code = run(command, directory / f"iteration-{iteration}.log", environment, args.timeout)
                tests, problems = parse_report(junit, names)
                report["iterations"].append({"side": side, "iteration": iteration, "command": command,
                                              "returncode": code, "tests": tests, "problems": problems})
                save(output, report)
        for side, (source, expected) in sources.items():
            identity(source, expected)
            if artifact_hashes(output / side / "build", listings[side], args.runtime) != hashes[side]:
                raise GateError(f"{side}: selected command/runtime artifacts changed during testing")
        report.update(compare(report["iterations"]))
        report["status"] = "complete"
        save(output, report)
        write_stdout(f"{len(names)} tests, {args.repeat} iterations per build; report: {output / 'report.json'}\n")
        return report["exit_code"]
    except (GateError, OSError, RuntimeError, ValueError, KeyError, ET.ParseError, subprocess.SubprocessError) as error:
        report["error"] = str(error)
        report["exit_code"] = 2
        if created:
            save(output, report)
        print(f"validation gate: {error}", file=sys.stderr)
        return 2
    except KeyboardInterrupt:
        report["exit_code"] = 130
        if created:
            save(output, report)
        return 130


if __name__ == "__main__":
    sys.exit(main())
