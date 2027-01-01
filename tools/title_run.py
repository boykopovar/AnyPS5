import argparse
import contextlib
import datetime
import errno
import json
import math
import ntpath
import os
import re
import shutil
import signal
import stat
import struct
import subprocess
import sys
import tempfile
import threading
import time
from collections import Counter
from pathlib import Path, PurePosixPath, PureWindowsPath

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import pad_input
import pad_timeline
import title_run_provenance
import unwrap_self
from audit_dump import comparison_path, same_reset_directory
from package_release import native_auxiliary_runtimes, windows_runtime
OUTCOMES = ("relink-failed", "crashed", "exited", "stalled", "frame-unreadable", "blank", "rendering")
TITLE_ID = re.compile(r"[A-Z]{4}[0-9]{5}")
TITLE_FIELDS = {"relink": list, "fixed_base": str, "executables": list, "seconds": int, "env": dict, "pad": dict, "files": dict, "hostapp_from_app0": bool, "smoke": bool}
FILE_ROOTS = ("app0", "data", "download0", "_sd")
FIXED_BASE_FLAGS = {"windows": "--windows-fixed-base", "linux": "--linux-fixed-base", "macos": "--macos-fixed-base"}
PAD_FIELDS = {"events", "after_s", "repeat", "gap_ms"}
PAD_AFTER_SECONDS = 5
REPORT_FILE = "anyps5-report.json"
SUMMARY_FIELDS = {"commit", "dirty", "presents", "window", "interval_start_s", "interval_end_s", "trace"}
FRAME_PERCENTILES = ("p50", "p90", "p99")
SHADER_COUNTS = ("compiled", "failed", "cacheHits")
UNSUPPORTED_KEYS = ("encoding", "opcode", "opcodeValue", "modifiers")
CANCELLED_EXIT = 130
KILLED_EXIT = 1
STOP_SIGNALS = ("SIGBREAK", "SIGINT") if os.name == "nt" else ("SIGTERM", "SIGINT")
LOCKED_ERRORS = (5, 32, 33, 145)
LOCKED_SECONDS = 30
cancellation = {"deferred": 0, "pending": False}


@contextlib.contextmanager
def cancel_on_stop_signals():
    numbers = [getattr(signal, name) for name in STOP_SIGNALS if hasattr(signal, name)]
    if threading.current_thread() is not threading.main_thread():
        yield
        return

    def cancel(number, frame):
        for stop in numbers:
            signal.signal(stop, signal.SIG_IGN)
        if cancellation["deferred"]:
            cancellation["pending"] = True
        else:
            raise KeyboardInterrupt

    previous = {number: signal.signal(number, cancel) for number in numbers}
    try:
        yield
    finally:
        cancellation["pending"] = False
        for number, handler in previous.items():
            signal.signal(number, signal.SIG_DFL if handler is None else handler)


@contextlib.contextmanager
def deferred_cancellation():
    cancellation["deferred"] += 1
    try:
        yield
    finally:
        cancellation["deferred"] -= 1
        if cancellation["pending"] and not cancellation["deferred"]:
            cancellation["pending"] = False
            raise KeyboardInterrupt


def retry_while_locked(action, what):
    deadline, delay = time.monotonic() + LOCKED_SECONDS, 0.1
    while True:
        if cancellation["pending"]:
            cancellation["pending"] = False
            raise KeyboardInterrupt
        try:
            return action()
        except OSError as error:
            if getattr(error, "winerror", None) not in LOCKED_ERRORS:
                raise
            if time.monotonic() >= deadline:
                raise OSError(f"{what}: still in use by another process after {LOCKED_SECONDS} s, for example an antivirus scan "
                              f"or a run that has not ended: {error}") from error
            if cancellation["pending"]:
                cancellation["pending"] = False
                raise KeyboardInterrupt from error
        time.sleep(delay)
        delay = min(delay * 2, 1.0)


def pad_text(pad, sequence):
    return pad_timeline.compile_timeline({"version": 1, "events": pad["events"]}, sequence, pad.get("repeat", 1), pad.get("gap_ms", 200))


def check_pad(pad):
    if "events" not in pad or not set(pad) <= PAD_FIELDS:
        raise ValueError(f"pad must hold events and may hold {', '.join(sorted(PAD_FIELDS - {'events'}))}")
    pad_timeline.integer(pad.get("after_s", PAD_AFTER_SECONDS), "pad.after_s", 0, 3600)
    pad_text(pad, pad_input.MAX_SEQUENCE)


def pad_comparison_path(path, resetting):
    if isinstance(path, PureWindowsPath) and not path.drive.startswith(("\\\\?\\", "\\\\.\\")):
        path = type(path)(ntpath.normpath(path))
    return comparison_path(path, missing=resetting)


def pad_in_reset(path, resetting):
    return resetting is not None and any(same_reset_directory(part, resetting) for part in (path, *path.parents))


def pad_paths_match(source, target, resetting=None, *, probe=True):
    first, second = pad_comparison_path(source, resetting), pad_comparison_path(target, resetting)
    if first.parts == second.parts:
        return True
    target_reset = pad_in_reset(second, resetting)
    if not target_reset and not pad_in_reset(first, resetting):
        try:
            return first.samefile(second)
        except FileNotFoundError:
            pass
    if str(first).casefold() != str(second).casefold():
        return False
    for left, right in zip(reversed(first.parents), reversed(second.parents)):
        if left.parts != right.parts:
            try:
                if not left.samefile(right):
                    return False
            except FileNotFoundError:
                break
        if same_reset_directory(left, resetting):
            break
    if not probe:
        return None
    from stubgen import case_insensitive_directory
    destination = resetting if target_reset else second
    return case_insensitive_directory(destination.parent)


def pad_directories(work, executable, resetting):
    directories = {work.parts: work}
    pending = [work]
    while pending:
        image = pending.pop() / executable
        resolved = pad_comparison_path(image, resetting)
        if pad_in_reset(resolved, resetting) or not resolved.is_file():
            continue
        for directory in (pad_comparison_path(image.parent, resetting), resolved.parent):
            if directory.parts not in directories:
                directories[directory.parts] = directory
                if not executable.is_absolute():
                    pending.append(directory)
    return directories


def check_pad_replay(pad, extra_env, child=None, work=None, before_reset=False, *, probe=True):
    if not pad:
        return
    if any(isinstance(value, str) and value and (key.upper() if os.name == "nt" else key) == "APS5_PAD_REPLAY"
           for key, value in extra_env.items()):
        raise ValueError("APS5_PAD_REPLAY conflicts with the pad timeline")
    if child is None:
        return
    replay = child.pop("APS5_PAD_REPLAY", None)
    if os.name == "nt":
        for key in list(child):
            if key.upper() == "APS5_PAD_REPLAY":
                replay = child.pop(key)
    if not replay:
        return
    work = work.resolve()
    resetting = work if before_reset else None
    directories = {work.parts: work}
    targets = [("pad-input.txt", work / "pad-input.txt")]
    for key, value in child.items():
        name = key.upper() if os.name == "nt" else key
        if name == "APS5_EBOOT" and value:
            directories.update(pad_directories(work, Path(value), resetting))
        if name == "APS5_PAD_RECORD" and value:
            targets.append((name, Path(value)))
    if not child.get("APS5_PAD_RECORD") and "APS5_TRACE_DIR" in child:
        targets.append(("APS5_PAD_RECORD", pad_record_path(work, child)))

    def locations(path):
        return [path] if path.is_absolute() else [directory / path for directory in directories.values()]

    outputs = [(name, path) for name, target in targets for path in locations(target)]
    needs_probe = False
    for source in locations(Path(replay)):
        for name, path in outputs:
            try:
                match = pad_paths_match(source, path, resetting, probe=probe)
                if match is None:
                    needs_probe = True
                elif match:
                    raise SystemExit(f"APS5_PAD_REPLAY conflicts with {name}: {path}")
            except (OSError, RuntimeError) as error:
                raise SystemExit(f"cannot compare APS5_PAD_REPLAY with {name}: {error}") from error
    return needs_probe


def check_pad_group(entry, work, performance, *, probe=True):
    if not entry.get("pad"):
        return
    extra_env = entry.get("env", {})
    child = dict(os.environ)
    child.pop("APS5_TRACE_DIR", None)
    child.update(extra_env)
    if performance:
        child = {key: value for key, value in child.items() if key.upper() not in ("APS5_PAD_RECORD", "APS5_TRACE_DIR")}
    return check_pad_replay(entry["pad"], extra_env, child, work, before_reset=True, probe=probe)


def pad_record_signature(path):
    info = path.stat()
    return info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns, info.st_ctime_ns


def pad_record_path(work, env):
    work = work.resolve()
    if env.get("APS5_PAD_RECORD"):
        return work / env["APS5_PAD_RECORD"]
    return work / (env.get("APS5_TRACE_DIR") or work) / "pad-record.txt"


def prepare_pad_recording(work, env):
    path = pad_record_path(work, env)
    if not env.get("APS5_PAD_RECORD"):
        env["APS5_PAD_RECORD"] = str(path)
    try:
        previous = pad_record_signature(path)
    except FileNotFoundError:
        previous = None
    return path, previous


def pad_record_ready(path, previous):
    try:
        if pad_record_signature(path) == previous:
            return False
        with path.open(encoding="utf-8") as recording:
            header = recording.readline(64)
            sample = recording.readline(256)
        if header != "APS5_PAD_RECORDING 1\n" or not re.fullmatch(r"[0-9]+ [0-9a-fA-F]+(?: [0-9]+){6}\n", sample):
            return False
        fields = sample.split()
        values = [int(value, 16 if index == 1 else 10) for index, value in enumerate(fields)]
        return values[0] <= 2**64 - 1 and values[1] <= 2**32 - 1 and all(value <= 255 for value in values[2:])
    except (OSError, UnicodeError, ValueError):
        return False


def note_unqueued_pad(pad, queued, elapsed, stream):
    if pad and queued is None:
        reason = "minimum input delay not reached" if elapsed < pad.get("after_s", PAD_AFTER_SECONDS) else "no fresh controller sample observed"
        target = stream if stream is not None else sys.stderr
        target = getattr(target, "buffer", target)
        target.write(f"[pad-input] timeline not queued: {reason}\n".encode())
        target.flush()


def inside(path, roots=()):
    pure = PurePosixPath(path)
    if "\\" in path or ":" in path or pure.is_absolute() or not pure.parts or ".." in pure.parts:
        return False
    return not roots or (len(pure.parts) > 1 and pure.parts[0] in roots)


def check_files(files):
    for destination, source in files.items():
        if not inside(destination, FILE_ROOTS):
            raise ValueError(f"files: {destination} must be a relative path under {', '.join(FILE_ROOTS)}")
        if not isinstance(source, dict) or len(source) != 1 or next(iter(source)) not in ("text", "content") or not isinstance(next(iter(source.values())), str):
            raise ValueError(f"files: {destination} must be {{\"text\": ...}} or {{\"content\": ...}}")
        if "content" in source and not inside(source["content"]):
            raise ValueError(f"files: {destination}: content must be a relative path inside --content")


def stage_files(files, work, content):
    missing = []
    for destination, source in files.items():
        target = work / destination
        content_name = source.get("content")
        content_file = content / content_name if content is not None and content_name is not None else None
        if content_name is not None and (content_file is None or not content_file.is_file()):
            if not target.is_file():
                missing.append(content_name)
            continue
        target.parent.mkdir(parents=True, exist_ok=True)
        try:
            target.unlink(missing_ok=True)
        except PermissionError as error:
            if os.name != "nt" or linked_path(target) or not target.is_file() or target.stat().st_mode & stat.S_IWRITE:
                raise
            remove_read_only(os.unlink, target, error)
        if content_file is None:
            with target.open("w", encoding="utf-8", newline="\n") as output:
                output.write(source["text"])
        else:
            shutil.copyfile(content_file, target)
    return missing


def load_json(text, source):
    def unique_fields(pairs):
        fields = {}
        for name, value in pairs:
            if name in fields:
                raise ValueError(f"{source}: duplicate field {name!r}")
            fields[name] = value
        return fields

    def finite_float(token):
        value = float(token)
        if not math.isfinite(value):
            raise ValueError(f"{source}: JSON numbers must be finite")
        return value

    try:
        return json.loads(text, object_pairs_hook=unique_fields, parse_float=finite_float, parse_constant=finite_float)
    except RecursionError as error:
        raise ValueError(f"{source}: JSON is nested too deeply") from error


def load_titles(path):
    titles = load_json(Path(path).read_text(encoding="utf-8-sig"), path)
    if not isinstance(titles, dict):
        raise ValueError(f"{path}: title catalog must be an object")
    for title_id, entry in titles.items():
        if not TITLE_ID.fullmatch(title_id):
            raise ValueError(f"{path}: {title_id} is not a title ID")
        if not isinstance(entry, dict):
            raise ValueError(f"{path}: {title_id}: title entry must be an object")
        for key, value in entry.items():
            if key not in TITLE_FIELDS:
                raise ValueError(f"{path}: {title_id}: unknown field {key}")
            if key == "seconds":
                if type(value) is not int or value < 1:
                    raise ValueError(f"{path}: {title_id}: seconds must be a positive integer")
            elif not isinstance(value, TITLE_FIELDS[key]):
                raise ValueError(f"{path}: {title_id}: {key} must be {TITLE_FIELDS[key].__name__}")
            if key == "env":
                try:
                    check_pad_replay(entry.get("pad"), value)
                except ValueError as error:
                    raise ValueError(f"{path}: {title_id}: {error}") from None
            if key in ("pad", "files"):
                try:
                    check_pad(value) if key == "pad" else check_files(value)
                except ValueError as error:
                    raise ValueError(f"{path}: {title_id}: {error}") from None
                continue
            items = value.values() if isinstance(value, dict) else value if isinstance(value, list) else []
            if not all(isinstance(item, str) for item in items):
                raise ValueError(f"{path}: {title_id}: {key} must hold strings")
    return titles


def host_is_intel():
    if os.name == "nt":
        return os.environ.get("PROCESSOR_IDENTIFIER", "").strip().lower().startswith("intel")
    if sys.platform == "darwin":
        if os.uname().machine != "x86_64":
            return False
        import ctypes

        translated = ctypes.c_int(-1)
        size = ctypes.c_size_t(ctypes.sizeof(translated))
        sysctl = ctypes.CDLL(None, use_errno=True).sysctlbyname
        sysctl.argtypes = (ctypes.c_char_p, ctypes.POINTER(ctypes.c_int), ctypes.POINTER(ctypes.c_size_t), ctypes.c_void_p, ctypes.c_size_t)
        result = sysctl(b"sysctl.proc_translated", ctypes.byref(translated), ctypes.byref(size), None, 0)
        if result == -1:
            return ctypes.get_errno() == errno.ENOENT
        return result == 0 and size.value == ctypes.sizeof(translated) and translated.value == 0
    try:
        return "GenuineIntel" in Path("/proc/cpuinfo").read_text(encoding="utf-8", errors="ignore")
    except OSError:
        return False


def relink_args(entry, platform, intel_host=False, frame_red_zone=False):
    args = ["--windows"] if platform == "windows" else []
    args += entry.get("relink", [])
    if platform == "macos" and "--macos" not in args:
        args.insert(0, "--macos")
    if platform == "windows" and frame_red_zone and "--frame-red-zone" not in args:
        if "--" in args:
            args.insert(args.index("--"), "--frame-red-zone")
        else:
            args.append("--frame-red-zone")
    if not any(flag in args for flag in ("--to-intel", "--to-rosetta", "--to-avx")):
        if intel_host:
            args.append("--to-intel")
        elif platform == "macos":
            args.append("--to-rosetta")
    if "fixed_base" in entry:
        if platform not in FIXED_BASE_FLAGS:
            raise ValueError(f"fixed_base is not supported on {platform}")
        args += [FIXED_BASE_FLAGS[platform], entry["fixed_base"]]
    for executable in entry.get("executables", []):
        args += ["--executable", executable]
    return args


RED_ZONE_SUMMARY = re.compile(
    r"^Red-zone framing: (\d+) of (\d+) red-zone leaves left unframed(?:, (\d+) images without function bounds)?\s*$",
    re.MULTILINE,
)
RED_ZONE_SKIPPED = re.compile(r"^Red-zone framing: skipped (\d+): (.+) in (.+?)\s*$", re.MULTILINE)
RED_ZONE_NO_BOUNDS = re.compile(r"^Red-zone framing: .+ has no function bounds in \.eh_frame and is not framed\s*$", re.MULTILINE)
RED_ZONE_EXECUTABLE = re.compile(r"^Executable: (.+?)\s*$", re.MULTILINE)


def _parse_red_zone_section(section):
    matches = RED_ZONE_SUMMARY.findall(section)
    if not matches:
        return None
    unframed_text, leaves_text, missing_text = matches[-1]
    skipped = [{"count": int(count), "reason": reason, "image": image}
               for count, reason, image in RED_ZONE_SKIPPED.findall(section)]
    images_without_bounds = int(missing_text) if missing_text else len(RED_ZONE_NO_BOUNDS.findall(section))
    return {"leaves": int(leaves_text), "unframed": int(unframed_text), "images_without_bounds": images_without_bounds, "skipped": skipped}


def parse_red_zone(text):
    normalized = text.replace("\r\n", "\n").replace("\r", "\n")
    final = re.split(r"^Relinking with .*$", normalized, flags=re.MULTILINE)[-1]
    parts = RED_ZONE_EXECUTABLE.split(final)
    main = _parse_red_zone_section(parts[0])
    if main is None:
        return None
    extras = {}
    for index in range(1, len(parts) - 1, 2):
        parsed = _parse_red_zone_section(parts[index + 1])
        if parsed is not None:
            extras[parts[index]] = parsed
    if extras:
        main["extra_executables"] = extras
    return main


ERROR = re.compile(r"what\(\):|libc\+\+abi(?:\.dylib)?: terminating(?![\w-])|FAIL:|FATAL|not implemented|unhandled exception|DEVICE_LOST|has not reached submission|Failed to load module:|error while loading shared libraries:")
WARNINGS = ("destroyed with GPU results pending", "guest memory changed while GPU results were pending")
STALL_SECONDS = 20
MACHINE_FIELDS = ("os", "gpu", "driver", "cpu")
MAX_WINDOW_MS = int(sys.float_info.max)


def first_error(text):
    lines = [line.strip() for line in text.splitlines()]
    notifications = [line for line in lines if line.startswith("[notification] ")]
    return next((line for line in lines if ERROR.search(line)), notifications[-1] if notifications else "")


def read_run_logs(run_dir):
    stdout = (run_dir / "stdout.log").read_text(encoding="utf-8", errors="replace")
    stderr = (run_dir / "stderr.log").read_text(encoding="utf-8", errors="replace")
    boundary = "\n" if stdout and stderr and not stdout.endswith(("\n", "\r")) else ""
    return stdout + boundary + stderr


def warning_counts(text):
    return {warning: text.count(warning) for warning in WARNINGS}


SUMMARY_TOKENS = re.compile(r'"(?:[^"\\]|\\.)*(?:"|\\?$)|[{}\[\],]|[^{}\[\],"\s]+')
SUMMARY_COLON = re.compile(r"[ \t\r\n]*:[ \t\r\n]*")


def summary_protocol_prefix(line):
    start = line.find("{")
    if start < 0:
        return False
    depth = 1
    field_start = True
    summary_field, declared_format = False, None
    decoder = json.JSONDecoder()
    for token in SUMMARY_TOKENS.finditer(line, start + 1):
        value = token.group()
        if value in ("{", "["):
            depth += 1
        elif value in ("}", "]"):
            depth -= 1
            if depth == 0:
                break
        elif value == "," and depth == 1:
            field_start = True
            continue
        elif depth == 1 and field_start and value.startswith('"'):
            colon = SUMMARY_COLON.match(line, token.end())
            if colon:
                try:
                    key = json.loads(value)
                    summary_field |= key in SUMMARY_FIELDS
                    if key == "format" and line[colon.end():colon.end() + 1] == '"':
                        declared_format, _ = decoder.raw_decode(line, colon.end())
                except ValueError:
                    pass
        field_start = False
    return declared_format == "aps5-bench/1" or (declared_format in (None, "") and summary_field)


def read_summary(path):
    intervals, captures = [], []
    native_lines, errors = [], {}
    for line in path.read_text(encoding="utf-8-sig", errors="replace").split("\n") if path.is_file() else []:
        try:
            decoded = load_json(line, path)
        except ValueError:
            if summary_protocol_prefix(line):
                errors["malformed_rows"] = errors.get("malformed_rows", 0) + 1
            continue
        if not isinstance(decoded, dict):
            if non_object_summary_row(decoded):
                errors["non_object_rows"] = errors.get("non_object_rows", 0) + 1
            continue
        declared_format = decoded.get("format")
        if not SUMMARY_FIELDS.intersection(decoded) or (isinstance(declared_format, str) and declared_format not in ("", "aps5-bench/1")):
            continue
        native_lines.append(decoded)
        if "interval_start_s" in decoded or "interval_end_s" in decoded:
            start, end = decoded.get("interval_start_s"), decoded.get("interval_end_s")
            window = decoded.get("window")
            duration = window.get("ms") if isinstance(window, dict) else None
            frames = decoded.get("presents")
            numeric = lambda value: (type(value) in (int, float) and 0 <= value <= MAX_WINDOW_MS and
                                     (type(value) is int or math.isfinite(value)))
            if (not numeric(start) or not numeric(end) or end < start or type(frames) is not int or
                    not 0 <= frames < 1 << 64 or not numeric(duration) or (frames and duration == 0)):
                continue
            intervals.append(decoded)
            continue
        frames = decoded.get("presents", 0)
        window = decoded.get("window", {})
        if type(frames) is not int or not 0 <= frames < 1 << 64 or not isinstance(window, dict):
            continue
        duration = window.get("ms", 0)
        if type(duration) not in (int, float) or not 0 <= duration <= MAX_WINDOW_MS or (frames and duration == 0):
            continue
        captures.append(decoded)
    lines = intervals or captures
    native = {}
    if any("commit" in line or "dirty" in line for line in native_lines):
        for line in native_lines:
            identity = {"commit": line.get("commit"), "dirty": line.get("dirty")}
            native.setdefault(json.dumps(identity, sort_keys=True), identity)
    presents = sum(line.get("presents", 0) for line in lines)
    seconds = sum(line.get("window", {}).get("ms", 0) / 1000 for line in lines)
    fps = presents / seconds if seconds else 0.0
    last = lines[-1] if lines else {}
    identity = {}
    for key in ("gpu", "driver", "os"):
        value = last.get(key)
        identity[key] = value if isinstance(value, str) else ""
    return {"presents": presents, "fps": round(fps, 1) if math.isfinite(fps) else 0.0, **identity,
            **({"native": list(native.values())} if native else {}), **({"native_errors": errors} if errors else {})}


def non_object_summary_row(value):
    summary_format = "aps5-bench/1"
    if not isinstance(value, list):
        return value == summary_format
    return bool(value) and (value[0] == summary_format or any(
        isinstance(item, dict) and item.get("format") == summary_format for item in value))


def section(document, name):
    value = document.get(name)
    return value if isinstance(value, dict) else {}


def valid_missing_function(entry):
    if not isinstance(entry, dict):
        return False
    name, library = entry.get("name"), entry.get("library")
    return (isinstance(name, str) and bool(name.strip()) and
            (library is None or isinstance(library, str) and bool(library.strip())))


def read_report(path):
    try:
        document = load_json(path.read_text(encoding="utf-8-sig"), path)
    except (OSError, ValueError):
        return None
    if not isinstance(document, dict) or document.get("format") != "anyps5-report":
        return None
    coverage, run, shaders = section(document, "coverage"), section(document, "run"), section(document, "shaders")
    missing, truncated = section(document, "missing"), section(document, "truncated")
    functions, unsupported = missing.get("functions"), shaders.get("unsupported")
    if not isinstance(functions, list) or any(not valid_missing_function(entry) for entry in functions):
        functions = None
    unsupported = [entry for entry in unsupported if isinstance(entry, dict)] if isinstance(unsupported, list) else unsupported
    result = {"averageFps": run.get("averageFps"),
            "incomplete": run.get("incomplete") if type(run.get("incomplete")) is bool else None,
            "longestFrameMs": run.get("longestFrameMs"),
            "frameMs": section(run, "frameMs") or None,
            "shaders": {name: shaders.get(name) for name in SHADER_COUNTS} if coverage.get("shaders") is True else None,
            "missing": functions if coverage.get("missing") is True and isinstance(functions, list) else None,
            "unsupported": unsupported if coverage.get("unsupported") is True and isinstance(unsupported, list) else None,
            "truncated": {"functions": truncated.get("functions", 0), "unsupported": truncated.get("unsupported", 0)}}
    if "anyps5" in document:
        identity = section(document, "anyps5")
        result["native"] = {"commit": identity.get("commit"), "modified": identity.get("modified")}
    return result


def take_report(work, run_dir):
    source = work / REPORT_FILE
    if not source.is_file():
        return None
    shutil.move(str(source), str(run_dir / REPORT_FILE))
    return read_report(run_dir / REPORT_FILE)


def validate_comparison(document):
    if not isinstance(document, dict) or not isinstance(document.get("titles"), dict):
        raise ValueError("comparison summary must be an object with a titles object")
    for title_id, title in document["titles"].items():
        if not isinstance(title, dict) or not isinstance(title.get("name"), str):
            raise ValueError(f"comparison title {title_id} must be an object with a name")
        runs = title.get("runs")
        if not isinstance(runs, list) or not runs:
            raise ValueError(f"comparison title {title_id} needs recorded runs")
        for run in runs:
            if not isinstance(run, dict) or run.get("outcome") not in OUTCOMES:
                raise ValueError(f"comparison title {title_id} has a run with an unrecognized outcome")
            report = run.get("report")
            if report is None:
                continue
            if not isinstance(report, dict):
                raise ValueError(f"comparison title {title_id} has a run whose report must be an object")
            for key in ("frameMs", "shaders", "truncated"):
                value = report.get(key)
                if value is not None and not isinstance(value, dict):
                    raise ValueError(f"comparison title {title_id} report {key} must be an object")
            for key in ("missing", "unsupported"):
                value = report.get(key)
                if value is not None and (not isinstance(value, list) or any(not isinstance(entry, dict) for entry in value)):
                    raise ValueError(f"comparison title {title_id} report {key} must be a list of objects")
                if key == "missing" and value is not None and any(not valid_missing_function(entry) for entry in value):
                    raise ValueError(f"comparison title {title_id} report missing must be a list of named functions")


def frame_is_uniform(path, tolerance=8):
    data = path.read_bytes()
    if data[:2] != b"BM":
        return None
    try:
        offset = struct.unpack_from("<I", data, 10)[0]
        header_size = struct.unpack_from("<I", data, 14)[0]
        width, height = struct.unpack_from("<ii", data, 18)
        planes = struct.unpack_from("<H", data, 26)[0]
        bits = struct.unpack_from("<H", data, 28)[0]
        compression = struct.unpack_from("<I", data, 30)[0]
    except struct.error:
        return None
    if (header_size < 40 or offset < 14 + header_size or width <= 0 or height == 0 or
            planes != 1 or compression != 0 or bits not in (24, 32)):
        return None
    channels = bits // 8
    stride = (width * channels + 3) & ~3
    if len(data) < offset + stride * abs(height) - (stride - width * channels):
        return None
    minimum, maximum = [255] * 3, [0] * 3
    for row in range(abs(height)):
        pixels = data[offset + row * stride:offset + row * stride + width * channels]
        for index in range(0, len(pixels), channels):
            for channel in range(3):
                value = pixels[index + channel]
                minimum[channel] = min(minimum[channel], value)
                maximum[channel] = max(maximum[channel], value)
                if maximum[channel] - minimum[channel] > tolerance:
                    return False
    return True


def classify(relinked, exit_code, summary_age, framed, last_frame_uniform):
    if not relinked:
        return "relink-failed"
    if exit_code is not None:
        return "crashed" if exit_code != 0 else "exited"
    if summary_age is None or summary_age > STALL_SECONDS or not framed:
        return "stalled"
    if last_frame_uniform is None:
        return "frame-unreadable"
    if last_frame_uniform:
        return "blank"
    return "rendering"


def cell(runs, cache):
    outcomes = [entry["outcome"] for entry in runs if entry["cache"] == cache]
    if not outcomes:
        return "-"
    if len(outcomes) == 1:
        return outcomes[0]
    return ", ".join(f"{outcome} {outcomes.count(outcome)}/{len(outcomes)}" for outcome in sorted(set(outcomes), key=OUTCOMES.index))


def worst(runs):
    return min((entry["outcome"] for entry in runs), key=OUTCOMES.index)


def worst_recorded(runs):
    return worst(runs) if runs and all(run.get("outcome") in OUTCOMES for run in runs) else None


def recorded_machine(run):
    machine = run.get("machine")
    machine = machine if isinstance(machine, dict) else {}
    return {field: value if isinstance(value := machine.get(field), str) and value.strip() else None
            for field in MACHINE_FIELDS}


def common_machine(titles):
    machines = [recorded_machine(run) for title in titles.values() for run in title["runs"]]
    return {field: machines[0][field] if machines and machines[0][field] is not None
            and all(machine[field] == machines[0][field] for machine in machines) else "" for field in MACHINE_FIELDS}


def recorded_context(summary, title):
    machine = recorded_machine(title["runs"][-1]) if title["runs"] else {}
    seconds, missing = title.get("seconds"), title.get("missing_content")
    context = {"contentVersion": title.get("version"), **{field: machine.get(field) for field in ("os", "cpu", "gpu", "driver")},
               "driverCache": summary.get("driver_cache")}
    context = {field: value if isinstance(value, str) and value.strip() else None for field, value in context.items()}
    context["requestedSeconds"] = seconds if type(seconds) is int and seconds > 0 else None
    context["runCaches"] = [run.get("cache") if run.get("cache") in ("cold", "warm") else None for run in title["runs"]]
    context["runMachines"] = [recorded_machine(run) for run in title["runs"]]
    context["missingContent"] = sorted(set(missing)) if isinstance(missing, list) and all(isinstance(item, str) for item in missing) else None
    return context


def comparison_context(summary, previous, title_id):
    contexts = {"before": recorded_context(previous, previous["titles"][title_id]),
                "now": recorded_context(summary, summary["titles"][title_id])}
    unknowns = {side: [field for field, value in context.items() if value is None
                      or field == "runCaches" and (not value or None in value)
                      or field == "runMachines" and (not value or any(None in machine.values() for machine in value))]
                for side, context in contexts.items()}
    differences = [field for field in contexts["before"] if all(field not in unknowns[side] for side in contexts)
                   and contexts["before"][field] != contexts["now"][field]]
    status = "differing" if differences else "unknown" if any(unknowns.values()) else "matched"
    return {**contexts, "status": status, "differences": differences, "unknowns": unknowns}


def compare(summary, previous):
    regressions, improvements = [], []
    for title_id, title in summary["titles"].items():
        if title_id not in previous["titles"] or comparison_context(summary, previous, title_id)["status"] != "matched":
            continue
        before, now = worst(previous["titles"][title_id]["runs"]), worst(title["runs"])
        if OUTCOMES.index(now) < OUTCOMES.index(before):
            regressions.append((title_id, before, now))
        elif OUTCOMES.index(now) > OUTCOMES.index(before):
            improvements.append((title_id, before, now))
    return regressions, improvements


def last_run(title):
    return title["runs"][-1]


def pair(before, now):
    return {"before": before, "now": now}


def fps_of(run):
    return None if run.get("outcome") == "relink-failed" else run.get("fps")


def report_field(run, name):
    return (run.get("report") or {}).get(name)


def shader_count(run, name):
    return (report_field(run, "shaders") or {}).get(name)


def distinct(entries, keys):
    return None if entries is None else len({json.dumps([entry.get(name) for name in keys]) for entry in entries})


def tally(entries, keys, count):
    totals = {}
    for entry in entries:
        key = json.dumps([entry.get(name) for name in keys])
        value = entry.get(count)
        totals[key] = totals.get(key, 0) + (value if isinstance(value, int) and not isinstance(value, bool) else 0)
    return totals


def diff_entries(before, now, keys, count):
    if before is None or now is None:
        return None
    left, right = tally(before, keys, count), tally(now, keys, count)

    def fields(key, **values):
        return {**dict(zip(keys, json.loads(key))), **values}

    return {"onlyBefore": [fields(key, **{count: left[key]}) for key in sorted(left) if key not in right],
            "onlyNow": [fields(key, **{count: right[key]}) for key in sorted(right) if key not in left],
            "both": [fields(key, before=left[key], now=right[key]) for key in sorted(left) if key in right]}


def missing_functions(run):
    return report_field(run, "missing")


def truncated_functions(run):
    return (report_field(run, "truncated") or {}).get("functions")


def unsupported_instructions(run):
    return report_field(run, "unsupported")


def truncated_unsupported(run):
    return (report_field(run, "truncated") or {}).get("unsupported")


def red_zone_unframed(title):
    rz = title.get("red_zone")
    return rz.get("unframed") if isinstance(rz, dict) and type(rz.get("unframed")) is int else None


def report_incomplete(run):
    value = report_field(run, "incomplete")
    return value if type(value) is bool else None


def compare_runs(summary, previous):
    compared = {}
    for title_id in sorted(set(summary["titles"]) & set(previous["titles"])):
        before, now = last_run(previous["titles"][title_id]), last_run(summary["titles"][title_id])
        before_frames = section(before.get("report") or {}, "frameMs")
        now_frames = section(now.get("report") or {}, "frameMs")
        entry = {"name": summary["titles"][title_id]["name"], "fps": pair(fps_of(before), fps_of(now)),
                 "context": comparison_context(summary, previous, title_id),
                 "outcomes": pair(worst_recorded(previous["titles"][title_id]["runs"]), worst_recorded(summary["titles"][title_id]["runs"])),
                 "provenance": {"before": title_run_provenance.qualification(before, previous.get("build")),
                                "now": title_run_provenance.qualification(now, summary.get("build"))},
                 "averageFps": pair(report_field(before, "averageFps"), report_field(now, "averageFps")),
                 "reportIncomplete": pair(report_incomplete(before), report_incomplete(now)),
                 "longestFrameMs": pair(report_field(before, "longestFrameMs"),
                                        report_field(now, "longestFrameMs")),
                 "frameMs": {name: pair(before_frames.get(name), now_frames.get(name)) for name in FRAME_PERCENTILES},
                 "shaders": {name: pair(shader_count(before, name), shader_count(now, name)) for name in SHADER_COUNTS},
                 "missingFunctions": diff_entries(missing_functions(before), missing_functions(now), ("library", "name"), "calls"),
                 "missingFunctionsCount": pair(distinct(missing_functions(before), ("library", "name")), distinct(missing_functions(now), ("library", "name"))),
                 "missingFunctionsTruncated": pair(truncated_functions(before), truncated_functions(now)),
                 "unsupportedInstructions": diff_entries(unsupported_instructions(before), unsupported_instructions(now), UNSUPPORTED_KEYS, "count"),
                 "unsupportedInstructionsCount": pair(distinct(unsupported_instructions(before), UNSUPPORTED_KEYS),
                                                      distinct(unsupported_instructions(now), UNSUPPORTED_KEYS)),
                 "unsupportedInstructionsTruncated": pair(truncated_unsupported(before), truncated_unsupported(now))}
        before_rz = red_zone_unframed(previous["titles"][title_id])
        now_rz = red_zone_unframed(summary["titles"][title_id])
        if before_rz is not None or now_rz is not None:
            entry["redZoneUnframed"] = pair(before_rz, now_rz)
        compared[title_id] = entry
    return compared


def display(value):
    if value is None:
        return "not recorded"
    return f"{value:.1f}" if isinstance(value, float) else str(value)


def display_incomplete(value):
    return "yes" if value is True else "no" if value is False else "not recorded"


def label(entry):
    if "name" in entry:
        return f"{entry['library']}/{entry['name']}" if entry.get("library") else entry["name"]
    modifiers = entry.get("modifiers")
    suffix = f", modifiers {json.dumps(modifiers)}" if modifiers is not None else ""
    return (f"{entry.get('opcode') or 'unnamed'} ({entry.get('encoding') or 'unknown encoding'}, "
            f"opcode value {entry.get('opcodeValue')}{suffix})")


def names(entries):
    return ", ".join(label(entry) for entry in entries)


def context_display(value):
    if isinstance(value, list):
        if value and all(isinstance(machine, dict) for machine in value):
            return "; ".join(f"run {index}: " + ", ".join(f"{field} {display(machine[field])}" for field in MACHINE_FIELDS)
                             for index, machine in enumerate(value, 1))
        return ", ".join(display(item) for item in value) if value else "none"
    return display(value)


def markdown_cell(value):
    escaped = value.replace("\\", "\\\\").replace("|", "\\|")
    return " ".join(escaped.splitlines())


def render_compare(compared):
    columns = ["Title", "ID", "Measure", "Before", "Now"]
    lines = ["| " + " | ".join(columns) + " |", "|" + "---|" * len(columns)]
    details = ["Recorded context compares content version, machine, requested time, cache classifications and missing content only; "
               "it does not establish scene, environment, resolution or native runtime identity equivalence. "
               "Scalar machine fields describe the last run; runMachines records every run in order. "
               "Numeric pairs use the last run; outcomes use the worst of all runs."]
    for title_id, title in compared.items():
        context = title["context"]
        details.append(f"{title['name']} ({title_id}), recorded comparison context: {context['status']}; "
                       f"differences: {', '.join(context['differences']) or 'none'}; "
                       f"unknown before: {', '.join(context['unknowns']['before']) or 'none'}; "
                       f"unknown now: {', '.join(context['unknowns']['now']) or 'none'}."
                       + (" Numeric pairs and outcome changes are exploratory; no improvement or regression is qualified." if context["status"] != "matched" else ""))
        measures = [
            ("Recorded comparison context", {side: context["status"] for side in ("before", "now")}),
            *((f"Context {field}", {side: context_display(context[side][field]) for side in ("before", "now")}) for field in context["before"]),
            ("Worst outcome", title["outcomes"]),
            ("Native runtime provenance", {side: title_run_provenance.label(title["provenance"][side]) for side in ("before", "now")}),
            ("FPS", title["fps"]),
            ("Average FPS (report)", title["averageFps"]),
            ("Native report incomplete", title["reportIncomplete"]),
            ("Longest frame (ms)", title["longestFrameMs"]),
            *((f"Frame time {name} (ms)", title["frameMs"][name]) for name in FRAME_PERCENTILES),
            ("Shaders compiled", title["shaders"]["compiled"]),
            ("Shaders failed", title["shaders"]["failed"]),
            ("Shader cache hits", title["shaders"]["cacheHits"]),
        ]
        if "redZoneUnframed" in title:
            measures.append(("Red-zone unframed (main conversion)", title["redZoneUnframed"]))
        for label, key in (("Missing functions", "missingFunctions"), ("Unsupported instructions", "unsupportedInstructions")):
            diff = title[key]
            omitted = title[key + "Truncated"]
            partial = any(isinstance(value, int) and value > 0 for value in omitted.values())
            measures.append((label + " (retained)" if partial else label, title[key + "Count"]))
            if partial:
                measures.append((label + " omitted", omitted))
                details.append(f"{title['name']} ({title_id}), {label.lower()}: lists are partial; "
                               "only before and only now describe retained entries, not proof of absence from the other run.")
            if diff and (diff["onlyBefore"] or diff["onlyNow"] or diff["both"]):
                details.append(f"{title['name']} ({title_id}), {label.lower()}: only before: {names(diff['onlyBefore']) or 'none'}; "
                               f"only now: {names(diff['onlyNow']) or 'none'}; in both: {len(diff['both'])}")
                field, unit = ("calls", "calls") if key == "missingFunctions" else ("count", "occurrences")
                before = ", ".join(f"{names([entry])}: {entry[field]}" for entry in diff["onlyBefore"]) or "none"
                now = ", ".join(f"{names([entry])}: {entry[field]}" for entry in diff["onlyNow"]) or "none"
                both = ", ".join(f"{names([entry])}: {entry['before']} -> {entry['now']}" for entry in diff["both"]) or "none"
                details.append(f"{title['name']} ({title_id}), {label.lower()} {unit}: "
                               f"only before: {before}; only now: {now}; in both: {both}")
        for label, values in measures:
            format_value = display_incomplete if label == "Native report incomplete" else display
            row = [title["name"], title_id, label, format_value(values["before"]), format_value(values["now"])]
            lines.append("| " + " | ".join(map(markdown_cell, row)) + " |")
        incomplete_sides = [side for side, key in (("baseline", "before"), ("candidate", "now"))
                            if title["reportIncomplete"][key] is True]
        if incomplete_sides:
            details.append(f"{title['name']} ({title_id}), native report incomplete on "
                           f"{', '.join(incomplete_sides)}; compared metrics may be partial.")
    return lines + [""] + details


def compare_json(summary, previous):
    return json.dumps({"format": "title-run-compare", "version": 1, "titles": compare_runs(summary, previous)}, indent=2)


def render_machines(summary):
    rows = [(title_id, index, recorded_machine(run)) for title_id, title in sorted(summary["titles"].items())
            for index, run in enumerate(title["runs"], 1)]
    if not rows or all(row[2] == rows[0][2] and None not in row[2].values() for row in rows):
        return []
    lines = ["Per-run machine evidence; the header shows only fields common to every run.", "",
             "| ID | Run | OS | GPU | Driver | CPU |", "|---|---|---|---|---|---|"]
    for title_id, index, machine in rows:
        values = [title_id, str(index), *(display(machine[field]).replace("|", "\\|").replace("\n", " ") for field in MACHINE_FIELDS)]
        lines.append("| " + " | ".join(values) + " |")
    return lines + [""]


def render_markdown(summary, previous=None):
    build, machine = summary["build"], common_machine(summary["titles"])
    header = f"AnyPS5 `{build['commit']}`" + (" (dirty)" if build["dirty"] else "") + (f", {build['note']}" if build["note"] else "")
    parts = [machine.get("os"), machine.get("gpu"), machine.get("driver") and f"driver {machine['driver']}",
             machine.get("cpu") and f"CPU {machine['cpu']}"]
    known = ", ".join(part for part in parts if part)
    header += f". {known}." if known else "."
    lengths = sorted({title["seconds"] for title in summary["titles"].values() if "seconds" in title}) or [summary["seconds"]]
    length = f"{lengths[0]} to {lengths[-1]}" if len(lengths) > 1 else lengths[0]
    header += f" {summary['runs']} run{'' if summary['runs'] == 1 else 's'} per title, {length} s each."
    lines = [header, "", "Build identity above records the source checkout. Native runtime identity is reported per run below.", ""]
    lines += render_machines(summary)
    lacking = [f"{title['name']} ({title_id}) {', '.join(title['missing_content'])}" for title_id, title in sorted(summary["titles"].items()) if title.get("missing_content")]
    if lacking:
        lines += [f"Ran without content: {'; '.join(lacking)}", ""]
    cancelled = summary.get("cancelled")
    if cancelled:
        stage = f"run {cancelled['run']}" if cancelled.get("run") else "preparation"
        lines += [f"Cancelled: {cancelled['name']} ({cancelled['title']}) during {stage}", ""]
    columns = ["Title", "ID", "Version", "Cold", "Warm", "FPS", "First error", "Native runtime provenance"] + (["Before"] if previous else [])
    if previous:
        regressions, improvements = compare(summary, previous)
        for label, changes in (("Regressions", regressions), ("Improvements", improvements)):
            if changes:
                names = ", ".join(f"{summary['titles'][title_id]['name']} ({title_id}) {before} -> {now}" for title_id, before, now in changes)
                lines += [f"{label} (recorded context matched): {names}", ""]
        missing = sorted(title_id for title_id in previous["titles"] if title_id not in summary["titles"])
        if missing:
            names = ", ".join(f"{previous['titles'][title_id]['name']} ({title_id})" for title_id in missing)
            lines += [f"Missing: {names}", ""]
    lines += ["| " + " | ".join(columns) + " |", "|" + "---|" * len(columns)]
    for title_id, title in sorted(summary["titles"].items()):
        runs = title["runs"]
        error = next((entry["first_error"] for entry in runs if entry["outcome"] != "rendering" and entry["first_error"]), "")
        row = [title["name"], title_id, title["version"], cell(runs, "cold"), cell(runs, "warm"), f"{runs[-1]['fps']:.1f}",
               error[:120],
               "; ".join(title_run_provenance.label(title_run_provenance.qualification(run, build)) for run in runs)]
        if previous:
            old = previous["titles"].get(title_id)
            row.append(worst(old["runs"]) if old else "new")
        lines.append("| " + " | ".join(map(markdown_cell, row)) + " |")
    all_rz_titles = [(title_id, title) for title_id, title in sorted(summary["titles"].items()) if isinstance(title.get("red_zone"), dict)]
    if all_rz_titles:
        is_relink_failed = lambda title: any(run.get("outcome") == "relink-failed" for run in title["runs"])
        rz_titles = [(title_id, title) for title_id, title in all_rz_titles if not is_relink_failed(title)]
        rz_incomplete = [(title_id, title) for title_id, title in all_rz_titles if is_relink_failed(title)]
        total_leaves = sum(title["red_zone"]["leaves"] for _, title in rz_titles)
        has_gap = lambda rz: rz["unframed"] > 0 or rz.get("images_without_bounds", 0) > 0
        gaps = []
        for title_id, title in rz_titles:
            rz = title["red_zone"]
            extra_gaps = {name: data for name, data in rz.get("extra_executables", {}).items() if has_gap(data)}
            if has_gap(rz) or extra_gaps:
                gaps.append((title_id, title, extra_gaps))
        incomplete_note = f", {len(rz_incomplete)} incomplete" if rz_incomplete else ""
        lines += ["", f"Red-zone framing: {len(rz_titles) - len(gaps)}/{len(rz_titles)} titles without coverage gaps ({total_leaves} leaves{incomplete_note})."]
        for title_id, title, extra_gaps in gaps:
            rz = title["red_zone"]
            parts = [f"{rz['unframed']}/{rz['leaves']} unframed"]
            if rz.get("images_without_bounds", 0) > 0:
                parts.append(f"{rz['images_without_bounds']} images without bounds")
            reasons = list(dict.fromkeys(item["reason"] for item in rz.get("skipped", [])))
            for name, data in extra_gaps.items():
                extra_desc = f"{name}: {data['unframed']}/{data['leaves']} unframed"
                if data.get("images_without_bounds", 0) > 0:
                    extra_desc += f", {data['images_without_bounds']} images without bounds"
                parts.append(extra_desc)
                for item in data.get("skipped", []):
                    if item["reason"] not in reasons:
                        reasons.append(item["reason"])
            suffix = f" ({', '.join(reasons)})" if reasons else ""
            lines.append(f"- {title['name']} ({title_id}): {', '.join(parts)}{suffix}")
        for title_id, title in rz_incomplete:
            lines.append(f"- {title['name']} ({title_id}): incomplete conversion")
    if previous and (compared := compare_runs(summary, previous)):
        lines += ["", *render_compare(compared)]
    return "\n".join(lines + [""])


def package_parameters(directory):
    checks = PathChecks()
    seen = set()
    for directory_path, subdirs, _ in os.walk(directory):
        folder = Path(directory_path)
        identity = checks.identity(folder)
        if identity is None or identity in seen:
            subdirs.clear()
            continue
        seen.add(identity)
        subdirs.sort()
        param = folder / "sce_sys/param.json"
        if param.is_file():
            yield param


def discover(directories, wanted=(), packages=None):
    found = {}
    for directory in directories:
        for param in sorted(package_parameters(directory)):
            package = param.parent.parent
            if not (package / "eboot.bin").is_file():
                continue
            data = load_json(param.read_text(encoding="utf-8-sig"), param)
            if not isinstance(data, dict):
                raise ValueError(f"{param}: package metadata must be an object")
            title_id = data.get("titleId")
            if not isinstance(title_id, str):
                raise ValueError(f"{param}: no titleId")
            if not TITLE_ID.fullmatch(title_id):
                raise ValueError(f"{param}: titleId {title_id!r} is not a title ID")
            if packages is not None:
                packages.append(package)
            if wanted and title_id not in wanted:
                continue
            if title_id in found:
                if package.samefile(found[title_id]["package"]):
                    continue
                raise ValueError(f"{title_id} found more than once: {found[title_id]['package']} and {package}")
            localized = data.get("localizedParameters", {})
            if not isinstance(localized, dict):
                raise ValueError(f"{param}: localizedParameters must be an object")
            language = localized.get("defaultLanguage", data.get("defaultLanguage", ""))
            if not isinstance(language, str):
                raise ValueError(f"{param}: defaultLanguage must be a string")
            if not language or language not in localized:
                language = "en-US"
            if language in localized:
                details = localized[language]
            else:
                details = next((entry for entry in localized.values() if isinstance(entry, dict)), {})
            if not isinstance(details, dict):
                raise ValueError(f"{param}: localized entry must be an object")
            version = data.get("contentVersion", "")
            if not isinstance(version, str):
                raise ValueError(f"{param}: contentVersion must be a string")
            name = details.get("titleName")
            found[title_id] = {"package": package, "version": version,
                               "name": name if isinstance(name, str) and name.strip() else title_id}
    return found


def unwrap_or_copy(source, target):
    target.parent.mkdir(parents=True, exist_ok=True)
    with source.open("rb") as stream:
        magic = stream.read(4)
    if magic == b"\x7fELF":
        shutil.copyfile(source, target)
    else:
        unwrap_self.unwrap(source, target)


def link_file(source, target):
    try:
        os.link(source, target)
    except OSError:
        shutil.copy2(source, target)


def copy_asset(source, target):
    if sys.platform == "linux" and source.is_file():
        try:
            import fcntl
            with source.open("rb") as original, target.open("xb") as cloned:
                fcntl.ioctl(cloned.fileno(), getattr(fcntl, "FICLONE", 0x40049409), original.fileno())
        except (ImportError, OSError):
            pass
        else:
            shutil.copystat(source, target)
            return
    shutil.copy2(source, target)


def link_tree(source, target, skip):
    checks = PathChecks()
    pending = [(source, target, frozenset())]
    while pending:
        folder, destination, ancestors = pending.pop()
        identity = checks.identity(folder)
        if identity in ancestors:
            raise ValueError(f"asset directory cycle at {folder}")
        parents = ancestors | {identity}
        for path in sorted(folder.iterdir()):
            if folder == source and path.name in skip:
                continue
            staged = destination / path.name
            if path.is_dir():
                staged.mkdir(parents=True, exist_ok=True)
                pending.append((path, staged, parents))
            else:
                destination.mkdir(parents=True, exist_ok=True)
                copy_asset(path, staged)


def lock_work(path):
    path.parent.mkdir(parents=True, exist_ok=True)
    handle = path.open("a+b")
    try:
        if os.name == "nt":
            import msvcrt
            handle.seek(0)
            msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError as error:
        handle.close()
        if error.errno in (errno.EACCES, errno.EAGAIN):
            return None
        raise SystemExit(f"cannot acquire work lock {path}: {error}") from error
    return handle


def module_dirs(entry):
    relink = entry.get("relink", [])
    return [relink[index + 1] for index in range(len(relink) - 1) if relink[index] == "--module-dir"]


STANDARD_MODULE_DIRS = ("sce_module", "sce_modules", "prx")
MODULE_MAGICS = (b"\x7fELF", b"\x4f\x15\x3d\x1d", b"\x54\x14\xf5\xee")
MODULE_SUFFIXES = (".prx", ".sprx", ".suprx", ".debug_prx")
NEEDED_MODULE = re.compile(r"^Needed module not converted: .+ at .+; add --module-dir (.+?)(?: and unwrap the SELF container)?$", re.MULTILINE)


def is_module(path):
    with path.open("rb") as file:
        return file.read(4) in MODULE_MAGICS


def package_executables(package, entry):
    return [path for path in (package / "eboot.bin", *(package / name for name in entry.get("executables", []))) if path.is_file()]


def relink_option_indices(entry):
    options = iter(enumerate(entry.get("relink", [])))
    for index, option in options:
        if option == "--":
            break
        yield index, option
        if option in ("--exclude-sce-module", "--module-dir", "--rpath"):
            next(options, None)


def scans_modules(entry):
    return all(option != "--skip-sce-module" for _, option in relink_option_indices(entry))


def stage_inputs(package, entry, source):
    unwrap_or_copy(package / "eboot.bin", source / "eboot.elf")
    if not scans_modules(entry):
        return
    if not (package / "sce_modules").is_dir():
        (source / "sce_module").mkdir(parents=True)
    executables = package_executables(package, entry)
    for directory in dict.fromkeys([*STANDARD_MODULE_DIRS, *module_dirs(entry)]):
        if not (package / directory).is_dir():
            continue
        (source / directory).mkdir(parents=True, exist_ok=True)
        for module in sorted(path for path in (package / directory).iterdir()
                             if path.is_file() and is_module(path) and not any(path.samefile(executable) for executable in executables)):
            unwrap_or_copy(module, source / directory / module.name)
    for executable in entry.get("executables", []):
        unwrap_or_copy(package / executable, source / executable)


def stage_other_modules(package, entry, source, kept, shipped=frozenset()):
    staged = {}
    if not scans_modules(entry):
        return staged
    given = {os.path.normcase(os.path.normpath(directory)) for directory in (*STANDARD_MODULE_DIRS, *module_dirs(entry))}
    executables = package_executables(package, entry)
    for folder, subdirs, names in os.walk(package):
        subdirs.sort()
        relative = Path(folder).relative_to(package)
        if os.path.normcase(os.path.normpath(relative)) in given:
            continue
        for name in sorted(names):
            module = Path(folder) / name
            target = source / relative / name
            if not name.lower().endswith(MODULE_SUFFIXES) or target.exists():
                continue
            if name.lower().endswith((".prx", ".sprx")) and Path(name).stem.lower() in shipped:
                continue
            try:
                if not module.is_file() or not is_module(module) or any(module.samefile(executable) for executable in executables):
                    continue
                unwrap_or_copy(module, target)
            except (unwrap_self.Refused, OSError):
                unstage([target], source, kept)
                continue
            staged.setdefault(relative.as_posix(), []).append(target)
    return staged


def needed_module_dirs(log, staged):
    return [directory for directory in dict.fromkeys(NEEDED_MODULE.findall(log)) if directory in staged]


def staged_folders(source):
    return {Path(folder) for folder, _, _ in os.walk(source)}


def unstage(paths, source, kept):
    for path in paths:
        path.unlink(missing_ok=True)
        for folder in path.parents:
            if folder == source or folder in kept or not folder.is_dir() or any(folder.iterdir()):
                break
            folder.rmdir()


def path_locations(path):
    return (Path(os.path.abspath(path)), comparison_path(path))


def linked_path(path):
    if path.is_symlink():
        return True
    if os.name != "nt" or not path.exists():
        return False
    try:
        return bool(path.lstat().st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT)
    except FileNotFoundError:
        return False


class PathChecks:
    def __init__(self):
        self.identities = {}
        self.ancestors = {}
        self.directories = {}

    def identity(self, path):
        key = path.parts
        if key not in self.identities:
            try:
                info = path.stat()
            except (FileNotFoundError, NotADirectoryError):
                self.identities[key] = None
            else:
                self.identities[key] = (info.st_dev, info.st_ino)
        return self.identities[key]

    def directory(self, path):
        key = path.parts
        if key not in self.directories:
            try:
                if sys.platform == "linux":
                    descriptor = os.open(path, os.O_RDONLY | os.O_DIRECTORY | os.O_CLOEXEC)
                    try:
                        info = os.fstat(descriptor)
                        try:
                            fields = Path(f"/proc/self/fdinfo/{descriptor}").read_text(encoding="ascii").splitlines()
                        except (OSError, UnicodeError) as error:
                            raise ValueError(f"cannot determine mount ID for {path}; readable /proc/self/fdinfo is required") from error
                        mounts = [line.split()[1:] for line in fields if line.startswith("mnt_id:")]
                        if len(mounts) != 1 or len(mounts[0]) != 1 or not mounts[0][0].isdigit():
                            raise ValueError(f"cannot determine mount ID for {path}; readable /proc/self/fdinfo is required")
                        mount = int(mounts[0][0])
                    finally:
                        os.close(descriptor)
                else:
                    info = path.stat()
                    if not stat.S_ISDIR(info.st_mode):
                        raise NotADirectoryError(str(path))
                    mount = None
            except (FileNotFoundError, NotADirectoryError):
                if path.is_dir():
                    raise ValueError(f"cannot inspect directory {path}; readable /proc/self/fdinfo is required")
                self.directories[key] = None
            else:
                identity = (info.st_dev, info.st_ino)
                self.identities[key] = identity
                self.directories[key] = (identity, mount)
        return self.directories[key]

    def contains(self, directory, path):
        if path.parts[:len(directory.parts)] == directory.parts:
            return True
        identity = self.identity(directory)
        if identity is None:
            return False
        key = path.parts
        if key not in self.ancestors:
            self.ancestors[key] = {self.identity(parent) for parent in (path, *path.parents)}
        return identity in self.ancestors[key]

    def same(self, first, second):
        identity = self.identity(first)
        return first.parts == second.parts or (identity is not None and identity == self.identity(second))


def check_work_directories(work, output, protected, checks):
    previous = checks.directory(output)
    for path in (work.parent, work):
        current = checks.directory(path)
        if current is not None and previous is not None and (
                current[0][0] != previous[0][0] or current[1] != previous[1] or os.path.ismount(path)):
            raise ValueError(f"work directory {work} crosses a mount boundary at {path}")
        if current is not None:
            previous = current
    root = checks.directory(work)
    if root is None:
        return
    pending = [work]
    visited = {}
    while pending:
        path = pending.pop()
        directory = checks.directory(path)
        if directory is None:
            continue
        identity, mount = directory
        if identity[0] != root[0][0] or mount != root[1] or (path != work and os.path.ismount(path)):
            raise ValueError(f"work directory {work} crosses a mount boundary at {path}")
        if identity in protected:
            raise ValueError(f"work directory {work} overlaps an input directory at {path}")
        if directory in visited:
            if mount is None and comparison_path(path).parts != comparison_path(visited[directory]).parts:
                raise ValueError(f"ambiguous directory aliases in work directory {work}: {path}")
            continue
        visited[directory] = path
        with os.scandir(path) as entries:
            for entry in entries:
                child = path / entry.name
                if not linked_path(child) and entry.is_dir(follow_symlinks=False):
                    pending.append(child)


def validate_layout(args, found, ids, titles, source, platform, packages=None):
    checks = PathChecks()
    package_trees = list(packages) if packages is not None else [title["package"] for title in found.values()]
    trees = list(package_trees)
    files = [args.titles, args.build / "CMakeCache.txt"]
    content = getattr(args, "content", None)
    if content is not None:
        files.extend(content / spec["content"] for title_id in ids
                     for spec in titles.get(title_id, {}).get("files", {}).values() if "content" in spec)
    if args.compare:
        files.append(args.compare)
    for title_id in ids:
        for directory in module_dirs(titles.get(title_id, {})):
            relative = PureWindowsPath(directory)
            if relative.drive or relative.root or ".." in relative.parts:
                raise ValueError(f"unsafe module directory for {title_id}: {directory!r}")
        for executable in titles.get(title_id, {}).get("executables", []):
            relative = PureWindowsPath(executable)
            if not relative.parts or relative.drive or relative.root or ".." in relative.parts:
                raise ValueError(f"unsafe executable path for {title_id}: {executable!r}")
    for title_id, title in found.items():
        package = title["package"]
        files.append(package / "eboot.bin")
        files.extend((package / "sce_module").glob("*.prx"))
        files.extend(package / executable for executable in titles.get(title_id, {}).get("executables", []))
    build_trees = [args.build / "core/relinker", args.build / "core/libs/libs"]
    pending = [(tree, True) for tree in trees] + [(tree, False) for tree in build_trees]
    visited = {}
    protected_directories = set()
    package_directories = set()
    while pending:
        tree, package = pending.pop()
        directory = checks.directory(tree)
        if directory is None:
            continue
        identity, mount = directory
        key = (directory, package)
        if key in visited:
            if mount is None and comparison_path(tree).parts != comparison_path(visited[key]).parts:
                raise ValueError(f"ambiguous input directory aliases: {tree}")
            continue
        visited[key] = tree
        protected_directories.add(identity)
        if package:
            package_directories.add(identity)
        try:
            listing = os.scandir(tree)
        except (FileNotFoundError, NotADirectoryError):
            continue
        with listing as entries:
            for entry in entries:
                path = tree / entry.name
                directory = entry.is_dir()
                if linked_path(path):
                    (trees if directory else files).append(path)
                    if package and directory:
                        package_trees.append(path)
                if directory:
                    pending.append((path, package))
    trees.extend(build_trees)
    files.extend(native_auxiliary_runtimes(platform, args.build))
    if platform == "windows":
        try:
            runtime = windows_runtime(args.build)
        except RuntimeError:
            pass
        else:
            files.extend(runtime / name for name in ("libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll"))
    directory_inputs = [(path, path_locations(path)) for path in trees]
    file_inputs = [(path, path_locations(path)) for path in files]
    containing_inputs = [(path, path_locations(path)) for path in (args.build, source, ROOT)]
    for path in (args.build, source, ROOT, *(parent for path in files for parent in path.parents)):
        identity = checks.identity(path)
        if identity is not None:
            protected_directories.add(identity)
    output = path_locations(args.out)
    if any(checks.identity(parent) in package_directories for destination in output for parent in (destination, *destination.parents)):
        raise ValueError(f"output directory {args.out} overlaps an input package directory")
    for path in package_trees:
        locations = path_locations(path)
        if any(checks.contains(origin, destination) for destination in output for origin in locations):
            raise ValueError(f"output directory {args.out} overlaps input {path}")
    for title_id in ids:
        work = args.out / "work" / title_id
        lock = work.with_suffix(".lock")
        if linked_path(work) or linked_path(lock):
            raise ValueError(f"unsafe linked work or lock path: {work}")
        locations = path_locations(work)
        if any(checks.contains(destination, origin) for destination in locations for origin in output):
            raise ValueError(f"work directory {work} overlaps output directory {args.out}")
        for path, origins in directory_inputs:
            if any(checks.contains(origin, destination) or checks.contains(destination, origin)
                   for destination in locations for origin in origins):
                raise ValueError(f"work directory {work} overlaps input {path}")
        for path, origins in [*file_inputs, *containing_inputs]:
            if any(checks.contains(destination, origin) for destination in locations for origin in origins):
                raise ValueError(f"work directory {work} overlaps input {path}")
        lock_locations = path_locations(lock)
        for path, origins in [*directory_inputs, *file_inputs, *containing_inputs]:
            if any(checks.same(destination, origin) for destination in lock_locations for origin in origins):
                raise ValueError(f"lock file {lock} overlaps input {path}")
        check_work_directories(work, args.out, protected_directories, checks)


def remove_read_only(function, path, error):
    if os.name != "nt" or linked_path(Path(path)):
        raise error[1] if isinstance(error, tuple) else error
    os.chmod(path, stat.S_IWRITE)
    function(path)


def reset_work(work):
    if linked_path(work):
        raise OSError(f"unsafe linked work directory: {work}")
    if work.exists():
        retry_while_locked(lambda: shutil.rmtree(work, **{"onexc" if sys.version_info >= (3, 12) else "onerror": remove_read_only}),
                           f"cannot clear {work}")
    work.mkdir(parents=True)


def prepare(title_id, found, entry, platform, build, work, frame_red_zone=False):
    package = found["package"]
    source = work / "input"
    stage_inputs(package, entry, source)
    kept = staged_folders(source)
    libraries = sorted((build / "core/libs/libs").glob("*.prx"))
    shipped = {library.stem.lower() for library in libraries}
    remaining = stage_other_modules(package, entry, source, kept, shipped)
    libs = work / "libs"

    def stage_libraries():
        libs.mkdir()
        for library in libraries:
            link_file(library, libs / library.name)

    options = dict(relink_option_indices(entry))
    defer_libraries = platform == "linux" and bool(remaining) and "--omit-unavailable-dependencies" in options.values()
    relink_entry = entry
    if defer_libraries and "--autorun" in options.values():
        relink_entry = {**entry, "relink": [arg for i, arg in enumerate(entry["relink"]) if options.get(i) != "--autorun"]}
    if platform == "linux" and not defer_libraries:
        stage_libraries()
    executable = work / (title_id + (".exe" if platform == "windows" else ""))
    relinker = build / "core/relinker" / ("relinker.exe" if platform == "windows" else "relinker")
    log_path = work / "relink.log"
    with log_path.open("w", encoding="utf-8") as log:
        command = [str(relinker), *relink_args(relink_entry, platform, host_is_intel(), frame_red_zone=frame_red_zone), str(source / "eboot.elf"), str(executable)]
        relinked = retry_while_locked(lambda: subprocess.run(command, stdout=log, stderr=subprocess.STDOUT), f"cannot start {relinker}")
    if relinked.returncode != 0:
        return None
    discovered = []
    log_offset = 0
    while remaining:
        with log_path.open("rb") as log:
            log.seek(log_offset)
            round_log = log.read().decode("utf-8", errors="replace").replace("\r\n", "\n").replace("\r", "\n")
        needed = needed_module_dirs(round_log, remaining)
        if not needed and not defer_libraries:
            break
        for directory in needed:
            remaining.pop(directory)
            discovered.append(directory)
        if defer_libraries and (not needed or not remaining):
            stage_libraries()
            defer_libraries = False
            relink_entry = entry
        flags = [argument for directory in discovered for argument in ("--module-dir", directory)]
        with log_path.open("a", encoding="utf-8") as log:
            log.write(f"Relinking with {' '.join(flags) or 'staged libraries'}\n")
            log.flush()
            log_offset = os.fstat(log.fileno()).st_size
            second_command = [
                str(relinker),
                *relink_args({**relink_entry, "relink": [*flags, *relink_entry.get("relink", [])]}, platform, host_is_intel(), frame_red_zone=frame_red_zone),
                str(source / "eboot.elf"),
                str(executable),
            ]
            relinked = retry_while_locked(lambda: subprocess.run(second_command, stdout=log, stderr=subprocess.STDOUT), f"cannot start {relinker}")
        if relinked.returncode != 0:
            return None
    for paths in remaining.values():
        unstage(paths, source, kept)
    link_tree(package, work / "app0", {"sce_module"})
    if entry.get("hostapp_from_app0"):
        (work / "hostapp").symlink_to("app0", target_is_directory=True)
    if platform != "linux":
        stage_libraries()
    for library in native_auxiliary_runtimes(platform, build):
        link_file(library, libs / library.name)
    if platform == "windows":
        runtime = windows_runtime(build)
        for name in ("libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll"):
            link_file(runtime / name, libs / name)
    return executable


if os.name == "nt":
    import ctypes
    from ctypes import wintypes

    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    kernel32.CreateJobObjectW.restype = wintypes.HANDLE
    kernel32.CreateJobObjectW.argtypes = (ctypes.c_void_p, wintypes.LPCWSTR)
    kernel32.AssignProcessToJobObject.argtypes = (wintypes.HANDLE, wintypes.HANDLE)
    kernel32.TerminateJobObject.argtypes = (wintypes.HANDLE, wintypes.UINT)
    kernel32.CloseHandle.argtypes = (wintypes.HANDLE,)
    kernel32.OpenProcess.restype = wintypes.HANDLE
    kernel32.OpenProcess.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
    kernel32.GetExitCodeProcess.argtypes = (wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD))
    kernel32.WaitForSingleObject.restype = wintypes.DWORD
    kernel32.WaitForSingleObject.argtypes = (wintypes.HANDLE, wintypes.DWORD)
    kernel32.QueryFullProcessImageNameW.argtypes = (wintypes.HANDLE, wintypes.DWORD, wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD))
    kernel32.GetProcessTimes.argtypes = (wintypes.HANDLE, *(ctypes.POINTER(ctypes.c_ulonglong),) * 4)
    kernel32.QueryInformationJobObject.argtypes = (wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD, ctypes.c_void_p)
    WindowCallback = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    user32.EnumWindows.argtypes = (WindowCallback, wintypes.LPARAM)
    user32.GetWindowThreadProcessId.argtypes = (wintypes.HWND, ctypes.POINTER(wintypes.DWORD))
    user32.IsWindowVisible.argtypes = (wintypes.HWND,)
    user32.SetWindowPos.argtypes = (wintypes.HWND, wintypes.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wintypes.UINT)
    user32.GetSystemMetrics.argtypes = (ctypes.c_int,)
    user32.PostMessageW.argtypes = (wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM)
    user32.GetWindowRect.argtypes = (wintypes.HWND, ctypes.POINTER(wintypes.RECT))
    user32.GetAncestor.restype = wintypes.HWND
    user32.GetAncestor.argtypes = (wintypes.HWND, wintypes.UINT)
    WinEventCallback = ctypes.WINFUNCTYPE(None, wintypes.HANDLE, wintypes.DWORD, wintypes.HWND, wintypes.LONG, wintypes.LONG, wintypes.DWORD, wintypes.DWORD)
    user32.SetWinEventHook.restype = wintypes.HANDLE
    user32.SetWinEventHook.argtypes = (wintypes.DWORD, wintypes.DWORD, wintypes.HMODULE, WinEventCallback, wintypes.DWORD, wintypes.DWORD, wintypes.DWORD)
    user32.UnhookWinEvent.argtypes = (wintypes.HANDLE,)
    user32.GetMessageW.argtypes = (ctypes.POINTER(wintypes.MSG), wintypes.HWND, wintypes.UINT, wintypes.UINT)
    user32.PeekMessageW.argtypes = (*user32.GetMessageW.argtypes, wintypes.UINT)
    user32.PostThreadMessageW.argtypes = (wintypes.DWORD, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM)

    def send_to_back(window):
        user32.SetWindowPos(window, wintypes.HWND(1), 0, 0, 0, 0, 0x4013)

    class ProcessIdList(ctypes.Structure):
        _fields_ = [("assigned", wintypes.DWORD), ("listed", wintypes.DWORD), ("ids", ctypes.c_size_t * 256)]


class Session:
    def __init__(self, command, cwd, env, stdout, stderr, owned=None, interactive=False):
        self.owned = os.path.normcase(os.path.realpath(owned or Path(command[0]).parent))
        if os.name == "nt":
            self.process = retry_while_locked(lambda: subprocess.Popen(command, cwd=cwd, env=env, stdout=stdout, stderr=stderr,
                                                                       creationflags=0 if interactive else subprocess.CREATE_NO_WINDOW),
                                              f"cannot start {command[0]}")
            self.handles, self.images = {}, {}
            self.job = kernel32.CreateJobObjectW(None, None)
            if not self.job or (not kernel32.AssignProcessToJobObject(self.job, int(self.process._handle)) and self.process.poll() is None):
                error = ctypes.get_last_error()
                if self.job:
                    kernel32.CloseHandle(self.job)
                self.process.kill()
                raise ctypes.WinError(error)
            self.placed = set()
            self.watcher = None
            self.watcher_thread = None
            if not interactive:
                ready = threading.Event()
                self.watcher_thread = threading.Thread(target=self.watch_windows, args=(ready,), daemon=True)
                self.watcher_thread.start()
                ready.wait()
        else:
            self.process = retry_while_locked(lambda: subprocess.Popen(command, cwd=cwd, env=env, stdout=stdout, stderr=stderr, start_new_session=True),
                                              f"cannot start {command[0]}")

    def job_process_ids(self):
        if self.job is None:
            return set()
        listing = ProcessIdList()
        kernel32.QueryInformationJobObject(self.job, 3, ctypes.byref(listing), ctypes.sizeof(listing), None)
        return set(listing.ids[:listing.listed])

    def process_ids(self):
        ids = self.job_process_ids()
        for pid in ids - self.handles.keys():
            self.handles[pid] = kernel32.OpenProcess(0x101000, False, pid)
            self.images[pid] = self.image_path(self.handles[pid]) if self.handles[pid] else ""
        return ids

    def windows(self):
        ids, found = self.process_ids(), []

        def visit(window, _):
            owner = wintypes.DWORD()
            user32.GetWindowThreadProcessId(window, ctypes.byref(owner))
            if owner.value in ids and user32.IsWindowVisible(window):
                found.append(window)
            return True

        user32.EnumWindows(WindowCallback(visit), 0)
        return found

    def watch_windows(self, ready):
        def created(hook, event, window, kind, child, thread, at):
            owner = wintypes.DWORD()
            if (kind == 0 and child == 0 and user32.GetAncestor(window, 2) == window
                    and user32.GetWindowThreadProcessId(window, ctypes.byref(owner)) and owner.value in self.job_process_ids()):
                send_to_back(window)

        callback = WinEventCallback(created)
        hook = user32.SetWinEventHook(0x8000, 0x8002, None, callback, 0, 0, 2)
        message = wintypes.MSG()
        user32.PeekMessageW(ctypes.byref(message), None, 0, 0, 0)
        self.watcher = kernel32.GetCurrentThreadId()
        ready.set()
        while user32.GetMessageW(ctypes.byref(message), None, 0, 0) > 0:
            pass
        user32.UnhookWinEvent(hook)

    def alive(self):
        self.process.poll()
        if os.name == "nt":
            return bool(self.process_ids())
        try:
            os.killpg(self.process.pid, 0)
        except PermissionError:
            return True
        except ProcessLookupError:
            return False
        return self.process.returncode is None or self.group_running()

    def group_running(self):
        try:
            if os.readlink("/proc/self") != str(os.getpid()):
                return True
            entries = [entry for entry in os.listdir("/proc") if entry.isdigit()]
        except OSError:
            return True
        for entry in entries:
            try:
                state, _, group = Path("/proc", entry, "stat").read_bytes().rpartition(b")")[2].split()[:3]
                if int(group) == self.process.pid and state not in (b"Z", b"X"):
                    return True
            except (OSError, ValueError):
                pass
        return False

    def image_path(self, handle):
        size = wintypes.DWORD(32768)
        buffer = ctypes.create_unicode_buffer(size.value)
        return os.path.normcase(os.path.realpath(buffer.value)) if kernel32.QueryFullProcessImageNameW(handle, 0, buffer, ctypes.byref(size)) else ""

    def exit_code(self):
        if os.name == "nt" and not self.process_ids():
            last = None
            for pid, handle in self.handles.items():
                code, times = wintypes.DWORD(), [ctypes.c_ulonglong() for _ in range(4)]
                if (handle and self.images[pid].startswith(self.owned) and kernel32.WaitForSingleObject(handle, 0) == 0 and kernel32.GetExitCodeProcess(handle, ctypes.byref(code))
                        and kernel32.GetProcessTimes(handle, *map(ctypes.byref, times)) and (last is None or times[0].value >= last[0])):
                    last = (times[0].value, code.value)
            if last:
                return last[1]
        return self.process.poll()

    def send_new_windows_to_back(self):
        if os.name == "nt":
            for window in set(self.windows()) - self.placed:
                send_to_back(window)
                self.placed.add(window)

    def close(self):
        if os.name == "nt":
            for window in self.windows():
                user32.PostMessageW(window, 0x10, 0, 0)
        else:
            try:
                os.killpg(self.process.pid, signal.SIGTERM)
            except (ProcessLookupError, PermissionError):
                pass

    def kill(self):
        if os.name == "nt":
            if self.job is not None:
                kernel32.TerminateJobObject(self.job, KILLED_EXIT)
                if self.watcher_thread is not None:
                    user32.PostThreadMessageW(self.watcher, 0x12, 0, 0)
                    self.watcher_thread.join()
                for handle in self.handles.values():
                    if handle:
                        kernel32.CloseHandle(handle)
                self.handles.clear()
                kernel32.CloseHandle(self.job)
                self.job = None
        else:
            try:
                os.killpg(self.process.pid, signal.SIGKILL)
            except (ProcessLookupError, PermissionError):
                pass
        self.process.wait()


@contextlib.contextmanager
def running(command, cwd, env, stdout, stderr, **options):
    started = []

    def start():
        with deferred_cancellation():
            started.append(Session(command, cwd, env, stdout, stderr, **options))

    try:
        start()
        yield started[0]
    finally:
        for session in started:
            session.kill()


CLOSE_SECONDS = 15
FRAME_ENV = {"APS5_DUMP_FRAMES": "100000", "APS5_DUMP_FRAMES_EVERY": "30", "APS5_DUMP_SCALE": "8"}


def collect_frames(work, destination):
    numbered = (path for path in work.glob("frame_*.bmp")
                if re.fullmatch(r"frame_[0-9]+", path.stem) and path.is_file())
    frames = sorted(numbered, key=lambda path: int(path.stem.split("_")[1]))
    keep = {frames[0], frames[len(frames) // 2], frames[-1]} if frames else set()
    destination.mkdir(parents=True, exist_ok=True)
    kept = []
    for frame in frames:
        if frame in keep:
            shutil.move(frame, destination / frame.name)
            kept.append(frame.name)
        else:
            frame.unlink()
    return kept


def run_title(executable, work, run_dir, seconds, extra_env, pad=None):
    inherited = {key: value for key, value in os.environ.items() if key not in ("ANYPS5_SHADER_CACHE_DIR", "ANYPS5_NO_SHADER_CACHE", "APS5_PAD_INPUT_FILE")}
    env = {**inherited, "SDL_WINDOW_NO_ACTIVATION_WHEN_SHOWN": "1",
           "APS5_TRACE_SUMMARY_EVERY": "10", "APS5_TRACE_DIR": str(run_dir), **FRAME_ENV,
           "MESA_SHADER_CACHE_DIR": str(work / "driver-cache"), "__GL_SHADER_DISK_CACHE_PATH": str(work / "driver-cache"), **extra_env}
    env.setdefault("SDL_AUDIODRIVER", "dummy")
    pad_file, queued = work / "pad-input.txt", None
    check_pad_replay(pad, extra_env, env, work)
    run_dir.mkdir(parents=True)
    (work / REPORT_FILE).unlink(missing_ok=True)
    if pad:
        recording = prepare_pad_recording(work, env)
        target = recording[0].resolve()
        conflict = target == pad_file.resolve()
        if not conflict and target.name.casefold() == pad_file.name and target.parent.is_dir() and target.parent.samefile(work):
            with tempfile.NamedTemporaryFile(dir=work, prefix="pad-") as probe:
                path = Path(probe.name)
                conflict = path.with_name(path.name.upper()).exists()
        if conflict:
            raise SystemExit(f"APS5_PAD_RECORD conflicts with the timeline command file {pad_file}")
        pad_file.unlink(missing_ok=True)
        env["APS5_PAD_INPUT_FILE"] = str(pad_file)
    with (run_dir / "stdout.log").open("wb") as stdout, (run_dir / "stderr.log").open("wb") as stderr, \
            running([str(executable)], work, env, stdout, stderr, owned=work) as session:
        started = time.monotonic()
        while session.alive() and time.monotonic() - started < seconds:
            if pad and queued is None and time.monotonic() - started >= pad.get("after_s", PAD_AFTER_SECONDS) and pad_record_ready(*recording):
                pad_timeline.queue_timeline(pad_file, pad_text(pad, pad_input.next_sequence(pad_file)))
                queued = round(time.monotonic() - started, 1)
            session.send_new_windows_to_back()
            time.sleep(0.1 if time.monotonic() - started < 10 else 0.5)
        elapsed = round(time.monotonic() - started, 1)
        note_unqueued_pad(pad, queued, elapsed, stderr)
        alive, ended = session.alive(), time.time()
        exit_code = None if alive else session.exit_code()
        if alive:
            session.close()
            deadline = time.monotonic() + CLOSE_SECONDS
            while session.alive() and time.monotonic() < deadline:
                time.sleep(0.5)
    text = read_run_logs(run_dir)
    summary_path = run_dir / "aps5-summary.jsonl"
    summary = read_summary(summary_path)
    report = take_report(work, run_dir)
    frames = collect_frames(work, run_dir / "frames")
    uniform = frame_is_uniform(run_dir / "frames" / frames[-1]) if frames else None
    age = ended - summary_path.stat().st_mtime if summary_path.is_file() else None
    cpu = re.search(r"host CPU (.+?): has", text)
    native = {"summary": summary.get("native", [{"commit": None, "dirty": None}] if summary_path.is_file() else []),
              "report": (report or {}).get("native", {"commit": None, "modified": None}) if (run_dir / REPORT_FILE).is_file() else None,
              **({"summary_errors": summary["native_errors"]} if "native_errors" in summary else {})}
    return {"outcome": classify(True, exit_code, age, bool(frames), uniform), "exit_code": exit_code, "seconds": elapsed,
            "presents": summary["presents"], "fps": summary["fps"], "first_error": first_error(text),
            "warnings": warning_counts(text), "frames": frames, "report": report, "native": native, "gpu": summary["gpu"], "driver": summary["driver"],
            "os": summary["os"], "cpu": cpu.group(1) if cpu else "", **({"pad_queued_s": queued} if pad else {})}


def performance_phase(executable, work, env, console, seconds, pad=None, capture=None):
    import performance_capture

    pad_file, queued = work / "pad-input.txt", None
    if pad:
        pad_file.unlink(missing_ok=True)
        env = dict(env, APS5_PAD_INPUT_FILE=str(pad_file))
        recording = prepare_pad_recording(work, env)
    result = {"state": "pending", "reason": "capture window has not completed", "warnings": []}
    requested_close, forced, exit_code = False, False, None
    elapsed = 0
    with running([str(executable)], work, env, console.stdout, console.stderr, owned=work, interactive=True) as session:
        started = time.monotonic()
        observed_processes = {session.process.pid}
        while session.alive() and time.monotonic() - started < seconds:
            if pad and queued is None and time.monotonic() - started >= pad.get("after_s", PAD_AFTER_SECONDS) and pad_record_ready(*recording):
                pad_timeline.queue_timeline(pad_file, pad_text(pad, pad_input.next_sequence(pad_file)))
                queued = round(time.monotonic() - started, 1)
            if capture:
                result = performance_capture.inspect_capture(*capture, metadata_only=True)
                if result["state"] != "pending":
                    if result["state"] == "ready":
                        captured = result["process_id"]
                        if os.name == "nt":
                            session.process_ids()
                            for process, image in session.images.items():
                                if image and image.startswith(session.owned + os.sep):
                                    observed_processes.add(process)
                        else:
                            try:
                                if os.getpgid(captured) == session.process.pid:
                                    observed_processes.add(captured)
                            except (ProcessLookupError, PermissionError):
                                pass
                    break
            time.sleep(0.25)
        alive = session.alive()
        elapsed = round(time.monotonic() - started, 3)
        note_unqueued_pad(pad, queued, elapsed, console.stderr)
        exit_code = None if alive else session.exit_code()
        if alive:
            requested_close = True
            session.close()
            deadline = time.monotonic() + CLOSE_SECONDS
            while session.alive() and time.monotonic() < deadline:
                time.sleep(0.1)
            forced = session.alive()
            if not forced:
                exit_code = session.exit_code()
    if capture:
        if os.name == "nt":
            for process, image in session.images.items():
                if image and image.startswith(session.owned + os.sep):
                    observed_processes.add(process)
        result = performance_capture.inspect_capture(*capture)
        if result["state"] == "pending":
            result = dict(result, state="incomplete")
        elif result["state"] == "complete":
            if result["process_id"] not in observed_processes:
                result = dict(result, state="invalid", reason="native trace process was not verified as an owned process")
            else:
                result["process_ownership"] = "verified"
            if exit_code not in (None, 0):
                result = dict(result, state="incomplete", reason="native process exited with a failure; trace evidence retained")
            if forced:
                result["warnings"].append("The owned native process required forced termination after capture.")
    else:
        result = {"state": "completed" if exit_code == 0 and not forced else "failed"}
    return dict(result, seconds=elapsed, exit_code=exit_code,
                cleanup={"close_requested": requested_close, "forced": forced}, pad_queued_s=queued)


def run_performance_title(executable, work, run_dir, seconds, extra_env, window_kind, window,
                          scene, warmup_seconds, title_id, content_version=None, pad=None, console=None):
    import performance_capture
    from performance_console import InteractiveConsole

    warmup = run_dir / "warmup"
    cache = work / "driver-cache"
    settings = {"MESA_SHADER_CACHE_DIR": str(cache), "__GL_SHADER_DISK_CACHE_PATH": str(cache), **extra_env}
    env, removed = performance_capture.clean_environment(os.environ, settings, run_dir, window_kind, window)
    ab_warnings = performance_capture.ab_schedule_warnings(env)
    cache_settings = {name.upper(): value for name, value in env.items()}
    if (cache_settings.get("ANYPS5_NO_SHADER_CACHE", "") not in ("", "0") or
            cache_settings.get("MESA_SHADER_CACHE_DISABLE", "").lower() in ("1", "true") or
            cache_settings.get("__GL_SHADER_DISK_CACHE") == "0"):
        raise ValueError("clean performance capture requires enabled shader caches; remove cache-disabling settings")
    warmup_env = dict(env, APS5_TRACE_DIR=str(warmup))
    warmup_env.pop("APS5_TRACE_FRAMES", None)
    warmup_env.pop("APS5_TRACE_SECONDS", None)
    check_pad_replay(pad, extra_env, env, work)
    check_pad_replay(pad, extra_env, warmup_env, work)
    run_dir.mkdir(parents=True)
    warmup.mkdir()
    restarted = False
    try:
        with contextlib.ExitStack() as resources:
            if console is None:
                console = resources.enter_context(InteractiveConsole())
            warmed = performance_phase(executable, work, warmup_env, console, warmup_seconds, pad)
            if warmed["state"] == "failed":
                result = {"state": "incomplete", "reason": "warm-up failed", "warnings": []}
            else:
                restarted = True
                result = performance_phase(executable, work, env, console, seconds, pad,
                                           (run_dir, window_kind, window, title_id, content_version))
            result.update(console=console.provenance, warmup=warmed)
    except BaseException as error:
        result = {"state": "incomplete", "reason": "interrupted" if isinstance(error, KeyboardInterrupt)
                  else "capture failed: " + type(error).__name__}
        (run_dir / "capture.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
        raise
    result.update(scene={"description": scene, "source": "operator", "verified": False},
                  removed_instrumentation=removed, cache={"directory": str(cache), "retained_across_restart": restarted,
                                                        "scene_warmed_verified": False})
    result["warnings"] = [*result.get("warnings", []), *ab_warnings]
    (run_dir / "capture.json").write_text(json.dumps(result, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    return result


def validate_performance_args(parser, args):
    import performance_capture

    window = args.trace_frames or args.trace_seconds
    if args.profile != "performance":
        if window or args.scene is not None or args.warmup_seconds is not None:
            parser.error("capture windows, --scene and --warmup-seconds require --profile performance")
        return
    if not window:
        parser.error("--profile performance requires --trace-frames or --trace-seconds")
    if len(args.ids) != 1:
        parser.error("--profile performance requires exactly one title ID")
    if not args.scene or not args.scene.strip() or len(args.scene) > 1024:
        parser.error("--profile performance requires a nonempty --scene of at most 1024 characters")
    if args.compare or args.json or args.smoke:
        parser.error("--profile performance cannot be combined with --compare, --json or --smoke")
    try:
        args.capture_window = performance_capture.parse_window(window)
    except ValueError as error:
        parser.error(str(error))
    args.capture_kind = "frames" if args.trace_frames else "seconds"
    args.warmup_seconds = args.warmup_seconds or 60


def source_root(build):
    cache = Path(build) / "CMakeCache.txt"
    if cache.is_file():
        for line in cache.read_text(encoding="utf-8-sig", errors="replace").split("\n"):
            key, _, value = line.partition("=")
            if key.startswith("CMAKE_HOME_DIRECTORY:") and value:
                return Path(value)
    return ROOT


def git(root, *args):
    try:
        done = subprocess.run(["git", "-C", str(root), *args], capture_output=True, text=True, encoding="utf-8", errors="replace")
    except OSError as error:
        raise SystemExit(f"cannot run git {' '.join(args)} in {root}: {error}")
    if done.returncode:
        raise SystemExit(f"git {' '.join(args)} failed in {root} (exit {done.returncode}): {done.stderr.strip()}")
    return done.stdout.strip()


def positive(text):
    try:
        value = int(text)
    except ValueError:
        value = 0
    if value < 1:
        raise argparse.ArgumentTypeError(f"{text!r} is not a positive integer")
    return value


def last_line(text):
    return next((line.strip() for line in reversed(text.splitlines()) if line.strip()), "")


def write_summary(output, summary):
    text = json.dumps(summary, indent=2, default=str)
    target = output / "summary.json"
    try:
        metadata = target.lstat()
    except FileNotFoundError:
        mode = None
    else:
        mode = stat.S_IMODE(metadata.st_mode) if stat.S_ISREG(metadata.st_mode) else None
    with tempfile.TemporaryDirectory(prefix=".summary-", dir=output) as directory:
        staged = Path(directory) / "summary.json"
        staged.write_text(text, encoding="utf-8")
        if mode is not None:
            staged.chmod(mode)
        staged.replace(target)


def saved_smoke_group(runs):
    samples = []
    for run in runs:
        fps = run.get("fps")
        if run["outcome"] == "rendering" and type(fps) in (int, float) and 0 <= fps <= sys.float_info.max:
            samples.append(float(fps))
    samples.sort()
    count = len(samples)
    fps = {"count": count, "min": None, "median": None, "max": None}
    if samples:
        lower, upper = samples[(count - 1) // 2], samples[count // 2]
        fps.update(min=samples[0], median=lower + (upper - lower) / 2, max=samples[-1])
    return {"outcomes": [run["outcome"] for run in runs], "fps": fps}


def saved_smoke_title(title):
    if title is None:
        return None
    groups = {"cold": [], "warm": [], "unknown": []}
    for run in title["runs"]:
        cache = run.get("cache")
        groups[cache if cache in ("cold", "warm") else "unknown"].append(run)
    version = title.get("version")
    return {"version": version if isinstance(version, str) else None,
            "groups": {cache: saved_smoke_group(runs) for cache, runs in groups.items() if runs}}


def render_saved_smoke_comparison(titles):
    lines = ["FPS uses recorded samples from rendering runs. Cold and warm are saved run labels.", "",
             "| Title | ID | Side | Version | Cache | Outcomes | FPS samples | Median FPS | FPS range |",
             "| --- | --- | --- | --- | --- | --- | ---: | ---: | ---: |"]
    for title_id, title in titles.items():
        for side in ("baseline", "candidate"):
            heading = [title["name"], title_id, side.capitalize()]
            entry = title[side]
            if entry is None:
                row = heading + ["-", "-", "not recorded", "-", "-", "-"]
                lines.append("| " + " | ".join(map(markdown_cell, row)) + " |")
                continue
            for cache, group in entry["groups"].items():
                outcomes = ", ".join(f"{name} {count}" for name, count in Counter(group["outcomes"]).items())
                fps = group["fps"]
                bounds = f"{display(fps['min'])} to {display(fps['max'])}" if fps["count"] else "-"
                row = heading + [entry["version"] or "-", cache, outcomes,
                                 f"{fps['count']}/{len(group['outcomes'])}", display(fps["median"]), bounds]
                lines.append("| " + " | ".join(map(markdown_cell, row)) + " |")
    return "\n".join(lines)


def compare_saved_smoke_runs(argv):
    parser = argparse.ArgumentParser(prog="title_run.py compare", description="Compare two saved smoke-run summaries.")
    parser.add_argument("baseline", type=Path, help="baseline summary.json")
    parser.add_argument("candidate", type=Path, help="candidate summary.json")
    parser.add_argument("--json", action="store_true", help="print the comparison as JSON")
    args = parser.parse_args(argv)
    summaries = []
    for path in (args.baseline, args.candidate):
        try:
            document = load_json(path.read_text(encoding="utf-8-sig"), path)
            if isinstance(document, dict) and document.get("format") == "anyps5-performance-capture/1":
                raise ValueError("expected a smoke-run summary, got a performance capture summary")
            validate_comparison(document)
        except (OSError, ValueError) as error:
            parser.error(f"{path}: {error}")
        summaries.append(document["titles"])
    baseline, candidate = summaries
    titles = {}
    for title_id in sorted(baseline.keys() | candidate.keys()):
        before, after = baseline.get(title_id), candidate.get(title_id)
        titles[title_id] = {"name": (after or before)["name"], "baseline": saved_smoke_title(before),
                            "candidate": saved_smoke_title(after)}
    if args.json:
        print(json.dumps({"format": "title-run-repeatability", "version": 1, "titles": titles}, indent=2, allow_nan=False))
    else:
        print(render_saved_smoke_comparison(titles))
    return 0


def host_platform():
    return "windows" if os.name == "nt" else "macos" if sys.platform == "darwin" else "linux"


def run_cli(argv, capture_resources):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    argv = sys.argv[1:] if argv is None else argv
    if argv and argv[0] == "compare":
        return compare_saved_smoke_runs(argv[1:])
    parser = argparse.ArgumentParser(description="Run titles repeatably and report each run's outcome.",
                                     epilog="Use %(prog)s compare --help to compare two saved summaries without running a title.")
    parser.add_argument("ids", nargs="*", help="title IDs to run (default: every title found)")
    parser.add_argument("--games", action="append", type=Path, required=True, help="directory searched for extracted packages")
    parser.add_argument("--build", type=Path, default=ROOT / "build")
    parser.add_argument("--out", type=Path)
    parser.add_argument("--runs", type=positive, help="runs per title (default: 2 smoke, 1 performance)")
    parser.add_argument("--seconds", type=positive, help="run length for every title (default: the title's, else 60)")
    parser.add_argument("--note", default="", help="free text for the report, e.g. 'main + #6814'")
    parser.add_argument("--compare", type=Path, help="summary.json of an earlier smoke run; the comparison uses the last run of each title in both")
    parser.add_argument("--json", action="store_true", help="with --compare, print the comparison as JSON instead of the table")
    parser.add_argument("--titles", type=Path, default=ROOT / "tools/titles.json")
    parser.add_argument("--content", type=Path, help="directory holding the files that titles.json names with \"content\"")
    parser.add_argument("--smoke", action="store_true", help="run the titles marked \"smoke\" in titles.json")
    parser.add_argument("--profile", choices=("smoke", "performance"), default="smoke")
    windows = parser.add_mutually_exclusive_group()
    windows.add_argument("--trace-frames", metavar="START:COUNT")
    windows.add_argument("--trace-seconds", metavar="START:LENGTH")
    parser.add_argument("--scene", help="operator description of the scene used for warm-up and capture")
    parser.add_argument("--warmup-seconds", type=positive, help="warm-up duration before each capture (default: 60)")
    parser.add_argument("--frame-red-zone", action="store_true", help="Windows: pass --frame-red-zone when relinking")
    args = parser.parse_args(argv)
    validate_performance_args(parser, args)
    args.ids = list(dict.fromkeys(args.ids))
    args.runs = args.runs or (1 if args.profile == "performance" else 2)
    if args.smoke and args.ids:
        parser.error("--smoke takes no title IDs")
    args.out = args.out or args.build / ("performance-runs" if args.profile == "performance" else "title-runs")
    if args.json and not args.compare:
        parser.error("--json needs --compare")
    try:
        previous = load_json(args.compare.read_text(encoding="utf-8-sig"), args.compare) if args.compare else None
        if isinstance(previous, dict) and previous.get("format") == "anyps5-performance-capture/1":
            parser.error(f"--compare requires a smoke-run summary, got a performance capture summary: {args.compare}")
        if args.compare:
            validate_comparison(previous)
    except (OSError, ValueError) as error:
        parser.error(f"--compare: {error}")
    platform = host_platform()
    if args.frame_red_zone and platform != "windows":
        parser.error("--frame-red-zone is only supported on Windows")
    frame_red_zone = bool(args.frame_red_zone)
    try:
        titles = load_titles(args.titles)
    except (OSError, ValueError) as error:
        parser.error(f"--titles: {error}")
    if args.smoke:
        args.ids = [title_id for title_id, entry in sorted(titles.items()) if entry.get("smoke")]
        if not args.ids:
            raise SystemExit(f"no title in {args.titles} is marked smoke")
    packages = []
    try:
        found = discover(args.games, args.ids, packages=packages)
    except (OSError, ValueError) as error:
        parser.error(f"--games: {error}")
    ids = args.ids or sorted(found)
    if not ids:
        raise SystemExit(f"no title package under --games: {', '.join(str(directory) for directory in args.games)}")
    missing = [title_id for title_id in ids if title_id not in found]
    if missing:
        raise SystemExit(f"not found under --games: {', '.join(missing)}")
    source = source_root(args.build)
    try:
        validate_layout(args, found, ids, titles, source, platform, packages=packages)
    except (OSError, RuntimeError, ValueError) as error:
        parser.error(f"unsafe title-run layout: {error}")
    pending_pad_checks = []
    for title_id in ids:
        work = args.out.resolve() / "work" / title_id
        entry = titles.get(title_id, {})
        if check_pad_group(entry, work, args.profile == "performance", probe=False):
            pending_pad_checks.append((entry, work))
    locks = {}
    for title_id in ids:
        handle = lock_work(args.out.resolve() / "work" / f"{title_id}.lock")
        locks[title_id] = capture_resources.enter_context(handle) if handle is not None else None
    busy = [title_id for title_id, handle in locks.items() if handle is None]
    if busy:
        raise SystemExit(f"already running in {args.out.resolve() / 'work'}: {', '.join(busy)}")
    for entry, work in pending_pad_checks:
        check_pad_group(entry, work, args.profile == "performance")
    if previous and args.ids:
        previous["titles"] = {title_id: title for title_id, title in previous["titles"].items() if title_id in ids}
    commit = git(source, "rev-parse", "--short", "HEAD")
    output = Path(tempfile.mkdtemp(prefix=f"{commit}-{datetime.datetime.now():%Y%m%d-%H%M%S}-", dir=args.out.resolve()))
    summary = {"build": {"commit": commit, "dirty": bool(git(source, "status", "--porcelain", "--untracked-files=no")), "note": args.note},
               "machine": {"os": "", "gpu": "", "driver": "", "cpu": ""}, "runs": args.runs, "seconds": args.seconds or 60,
               "driver_cache": "isolated" if platform == "linux" else "shared (not isolated)", "titles": {}}
    if args.profile == "performance":
        summary.update(profile="performance", format="anyps5-performance-capture/1", scene=args.scene,
                       window={"kind": args.capture_kind, "spec": list(args.capture_window)})
    progress = sys.stderr if args.json else sys.stdout
    capture_console = None
    current = {}

    def save_summary():
        if args.profile == "smoke":
            summary["machine"] = common_machine(summary["titles"])
        write_summary(output, summary)

    def record_cancellation(kind, error, trace):
        if kind is None or not issubclass(kind, KeyboardInterrupt) or "title" not in current:
            return False
        title_id, number = current["title"], current["run"]
        if current["runs"]:
            entry_summary = {"name": found[title_id]["name"], "version": found[title_id]["version"], "seconds": current["seconds"],
                             "missing_content": current["missing"], "runs": current["runs"]}
            if current.get("red_zone") is not None:
                entry_summary["red_zone"] = current["red_zone"]
            summary["titles"][title_id] = entry_summary
        summary["cancelled"] = {"title": title_id, "name": found[title_id]["name"], "run": number}
        cancelled_rz = current.get("red_zone")
        log_path = current.get("log_path")
        if isinstance(log_path, Path) and log_path.is_file():
            try:
                if cancelled_rz is None:
                    cancelled_rz = parse_red_zone(log_path.read_text(encoding="utf-8", errors="replace"))
                dest_log = output / title_id / "relink.log"
                if not dest_log.exists():
                    dest_log.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(log_path, dest_log)
            except OSError:
                pass
        if not current["runs"] and cancelled_rz is not None:
            summary["cancelled"]["red_zone"] = cancelled_rz
        save_summary()
        if args.profile != "performance":
            (output / "summary.md").write_text(render_markdown(summary, previous), encoding="utf-8")
        print(f"{title_id} {f'run{number}' if number else 'preparation'}: cancelled", file=progress, flush=True)
        print(f"written to {output}", file=progress, flush=True)
        return False

    capture_resources.push(record_cancellation)
    for title_id in ids:
        entry = titles.get(title_id, {})
        seconds = args.seconds or entry.get("seconds", 60)
        work = args.out.resolve() / "work" / title_id
        missing = []
        current.update(title=title_id, seconds=seconds, run=None, runs=[], missing=missing, red_zone=None, log_path=None)
        try:
            reset_work(work)
        except OSError as error:
            parser.error(f"cannot reset work directory {work}: {error}")
        current["log_path"] = work / "relink.log"
        red_zone = None
        try:
            executable = prepare(title_id, found[title_id], entry, platform, args.build, work, frame_red_zone=frame_red_zone)
            missing = stage_files(entry.get("files", {}), work, args.content) if executable else []
        except (unwrap_self.Refused, OSError, RuntimeError, TypeError, ValueError) as error:
            work.mkdir(parents=True, exist_ok=True)
            log_path = work / "relink.log"
            if log_path.is_file():
                red_zone = parse_red_zone(log_path.read_text(encoding="utf-8", errors="replace"))
                current["red_zone"] = red_zone
            log_path.write_text(f"{type(error).__name__}: {error}\n", encoding="utf-8")
            executable = None
        if missing:
            print(f"{title_id}: --content lacks {', '.join(missing)}; running without", file=progress, flush=True)
        (output / title_id).mkdir(parents=True, exist_ok=True)
        shutil.copyfile(work / "relink.log", output / title_id / "relink.log")
        if red_zone is None:
            red_zone = parse_red_zone((work / "relink.log").read_text(encoding="utf-8", errors="replace"))
        runs = []
        current.update(runs=runs, missing=missing, red_zone=red_zone)
        for number in range(1, args.runs + 1):
            current["run"] = number
            if args.profile == "performance" and executable is None:
                failed = {"state": "incomplete", "reason": "title conversion failed", "warnings": [],
                          "relink_log": "../relink.log"}
                destination = output / title_id / f"run{number}"
                destination.mkdir()
                (destination / "capture.json").write_text(json.dumps(failed, indent=2) + "\n", encoding="utf-8")
                runs.append({"run": number, **failed})
                print(f"{title_id} capture{number}: incomplete", file=progress, flush=True)
                continue
            if executable is None:
                log = (work / "relink.log").read_text(encoding="utf-8", errors="replace")
                result = {"outcome": "relink-failed", "exit_code": None, "seconds": 0, "presents": 0, "fps": 0.0,
                          "first_error": first_error(log) or last_line(log),
                          "warnings": {}, "frames": [], "report": None}
            elif args.profile == "performance":
                try:
                    if capture_console is None:
                        from performance_console import InteractiveConsole
                        capture_console = capture_resources.enter_context(InteractiveConsole())
                    result = run_performance_title(executable, work, output / title_id / f"run{number}", seconds,
                        entry.get("env", {}), args.capture_kind, args.capture_window, args.scene,
                        args.warmup_seconds, title_id, found[title_id]["version"], entry.get("pad"), console=capture_console)
                except (OSError, RuntimeError, ValueError) as error:
                    result = {"state": "invalid", "reason": str(error), "warnings": []}
                    destination = output / title_id / f"run{number}"
                    destination.mkdir(exist_ok=True)
                    report = destination / "capture.json"
                    if not report.exists():
                        report.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
                runs.append({"run": number, **result})
                print(f"{title_id} capture{number}: {result['state']}", file=progress, flush=True)
                continue
            else:
                result = run_title(executable, work, output / title_id / f"run{number}", seconds, entry.get("env", {}), entry.get("pad"))
            result["machine"] = {key: result.pop(key, "") for key in MACHINE_FIELDS}
            runs.append({"run": number, "cache": "cold" if number == 1 else "warm", **result})
            print(f"{title_id} run{number}: {result['outcome']}", file=progress, flush=True)
        entry_summary = {"name": found[title_id]["name"], "version": found[title_id]["version"], "seconds": seconds, "missing_content": missing, "runs": runs}
        if red_zone is not None:
            entry_summary["red_zone"] = red_zone
        summary["titles"][title_id] = entry_summary
        save_summary()
        current.clear()
    save_summary()
    if args.profile == "performance":
        print(f"written to {output}", file=progress)
        return 0 if all(run.get("state") == "complete" for title in summary["titles"].values()
                        for run in title["runs"]) else 1
    report = render_markdown(summary, previous)
    (output / "summary.md").write_text(report, encoding="utf-8")
    if args.json:
        print(compare_json(summary, previous))
    else:
        print(report)
    print(f"written to {output}", file=progress)
    return 0


def main(argv=None):
    with cancel_on_stop_signals():
        try:
            with contextlib.ExitStack() as resources:
                return run_cli(argv, resources)
        except KeyboardInterrupt:
            return CANCELLED_EXIT


if __name__ == "__main__":
    raise SystemExit(main())
