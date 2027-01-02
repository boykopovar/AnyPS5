import argparse
import codecs
import copy
import hashlib
import json
import math
import os
from fractions import Fraction
from pathlib import Path, PurePosixPath
import re
import stat
import statistics
import sys


MAX_JSON_BYTES = 16 * 1024 * 1024
MAX_LOG_BYTES = 128 * 1024 * 1024
MAX_TREE_BYTES = 64 * 1024 * 1024 * 1024
MAX_TREE_FILES = 50000
MAX_FRAMES = 1000000
MAX_REPLAY_MEASUREMENT = 1e15
INTEGER_FIELDS = (
    "frames", "kept_reservations", "submits", "park_restores", "pace_timeouts",
    "stale_registrations", "failed_registrations", "threads", "released_waits",
    "of_them_from_earlier_writes", "of_them_synthesized", "unfinished", "frames_compared",
)
NUMBER_FIELDS = (
    "replay_s", "fps", "delta_mib", "pace_wait_s", "skipped_mib", "pixels_identical",
    "load_s", "journal_s",
)
HOST_ENVIRONMENT_PREFIXES = ("APS5_", "ANYPS5_", "VK_", "SDL_")
HOST_KEYS = {
    "system": {"os", "cpu", "cpu_threads", "memory_mib", "cpu_gate"},
    "sdl": {"linked", "compiled"},
    "gpu": {"device", "type", "vendor_id", "device_id", "vulkan_api", "driver",
            "driver_info", "driver_version", "driver_version_raw", "subgroup_size",
            "device_local_mib", "candidates", "present_modes", "present_mode_requested"},
    "memory": {"host_visible_device_local_mib", "host_import_alignment", "placed_maps"},
    "shader_cache": {"state", "size_mib"},
}
HOST_SOURCES = {"redactions", "os", "cpu", "cpu_threads", "memory", "cpu_gate",
                "sdl_linked", "sdl_compiled", "shader_cache", "environment"}
WARM_METRICS = {"warm_ms_per_frame": "ms_per_frame", "warm_gpu_ms_per_frame": "gpu_ms_per_frame"}
METRICS = ("replay_s", "fps", "p50_ms", *WARM_METRICS)
LIMITATIONS = (
    "Replay throughput is not title FPS or a measurement of unrecorded title work.",
    "Replay times are printed to 0.001 s; per-frame each values are truncated whole milliseconds.",
    "Legacy native replay results round skipped_mib to 0.1 MiB, so zero does not prove that no memory was skipped.",
    "Host format 1 does not identify a physical-device UUID or the compiled dirty state.",
    "Final display-buffer comparisons do not establish every-frame or temporal correctness.",
    "Descriptive observations do not establish statistical significance or a trusted speedup.",
)


def _replay_unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate JSON key: {key}")
        result[key] = value
    return result


def _replay_reject_constant(value):
    raise ValueError(f"non-finite JSON value: {value}")


def load_replay_json(data, max_bytes=MAX_JSON_BYTES):
    if type(max_bytes) is not int or max_bytes <= 0:
        raise ValueError("JSON byte limit must be positive")
    if not isinstance(data, (str, bytes)):
        raise ValueError("JSON input must be UTF-8 text or bytes")
    try:
        raw = data.encode("utf-8") if isinstance(data, str) else data
        if len(raw) > max_bytes:
            raise ValueError(f"JSON exceeds {max_bytes} bytes")
        value = json.loads(raw.decode("utf-8"), object_pairs_hook=_replay_unique_object,
                           parse_constant=_replay_reject_constant)
        pending = [value]
        while pending:
            current = pending.pop()
            if isinstance(current, dict):
                pending.extend(current.values())
            elif isinstance(current, list):
                pending.extend(current)
            elif isinstance(current, float) and not math.isfinite(current):
                raise ValueError("non-finite JSON number")
        return value
    except (UnicodeError, json.JSONDecodeError, RecursionError, OverflowError) as error:
        raise ValueError(f"invalid replay JSON: {error}") from error


def _replay_lines(text, start, end):
    while start < end:
        stop = text.find("\n", start, end)
        stop = end if stop < 0 else stop + 1
        yield text[start:stop]
        start = stop


def parse_replay_host_report(stderr, expected_commit=None):
    if not isinstance(stderr, str) or len(stderr.encode("utf-8")) > MAX_LOG_BYTES:
        raise ValueError("host report log is not bounded UTF-8 text")
    if expected_commit is not None and not re.fullmatch(r"[0-9a-fA-F]{40}", expected_commit):
        raise ValueError("expected commit must be a full 40-character SHA")
    markers = list(re.finditer(r"^AnyPS5 host report \(format ([^\r\n]+)\)\r?$", stderr, re.MULTILINE))
    if not markers:
        raise ValueError("actual invocation host report is missing")
    if len(markers) > 16:
        raise ValueError("too many invocation host reports")
    reports = []
    raw_blocks = []
    for index, marker in enumerate(markers):
        if marker.group(1) != "1":
            raise ValueError("unsupported invocation host report format")
        end = markers[index + 1].start() if index + 1 < len(markers) else len(stderr)
        source_lines = _replay_lines(stderr, marker.start(), end)
        header = next(source_lines)
        first = next(source_lines, "")
        if not first.startswith("commit: "):
            raise ValueError("host report commit is missing")
        report = {"commit": first.rstrip("\r\n")[8:], "unavailable": []}
        raw_end = len(header) + len(first)
        section = None
        sections = []
        for source_line in source_lines:
            line = source_line.rstrip("\r\n")
            if line.startswith("[") and line.endswith("]"):
                name = line[1:-1]
                if name not in (*HOST_KEYS, "vulkan", "environment", "unavailable"):
                    break
                if name in sections:
                    raise ValueError(f"duplicate host report section: {name}")
                section = name
                sections.append(name)
                if name != "unavailable":
                    report[name] = {}
                raw_end += len(source_line)
                continue
            if section is None:
                raise ValueError("host report has text before its first section")
            if section == "unavailable":
                if not re.fullmatch(r"[A-Za-z0-9_]+", line) and line.partition(": ")[0] not in HOST_SOURCES:
                    break
                report[section].append(line)
            elif section == "environment" and line == "none":
                if report[section]:
                    raise ValueError("host report environment mixes none and values")
                report[section]["none"] = ""
            else:
                if ": " not in line:
                    break
                key, value = line.split(": ", 1)
                if section == "environment" and not key.startswith(HOST_ENVIRONMENT_PREFIXES):
                    break
                if section == "memory" and key not in HOST_KEYS[section]:
                    break
                if section in HOST_KEYS and key not in HOST_KEYS[section]:
                    raise ValueError(f"unknown host report {section} field: {key}")
                if not re.fullmatch(r"[A-Za-z0-9_]+", key) or (not value and section != "environment") or len(value) > 16384:
                    break
                if key in report[section] or "none" in report[section]:
                    raise ValueError(f"duplicate host report field: {section}.{key}")
                report[section][key] = value
            raw_end += len(source_line)
        required_sections = {"system", "sdl", "gpu", "shader_cache", "environment"}
        if not required_sections.issubset(sections):
            raise ValueError("host report is incomplete")
        for section in ("system", "sdl"):
            if set(report[section]) != HOST_KEYS[section]:
                raise ValueError(f"host report {section} is incomplete")
        if "device" not in report["gpu"] or "state" not in report["shader_cache"]:
            raise ValueError("host report GPU or cache state is incomplete")
        if report["gpu"]["device"] != "none selected":
            if set(report["gpu"]) != HOST_KEYS["gpu"] or "vulkan" not in report:
                raise ValueError("selected GPU host report is incomplete")
        elif "memory" in report:
            raise ValueError("host report lists memory facts without a GPU")
        if "memory" in report and set(report["memory"]) != HOST_KEYS["memory"]:
            raise ValueError("host report memory is incomplete")
        if not report["environment"]:
            raise ValueError("host report environment is incomplete")
        if report["environment"] == {"none": ""}:
            report["environment"] = {}
        if reports and report != reports[0]:
            raise ValueError("contradictory invocation host reports")
        reports.append(report)
        raw_blocks.append(stderr[marker.start():marker.start() + raw_end])
    host = reports[0]
    host["raw"] = "".join(raw_blocks)
    host["sha256"] = hashlib.sha256(host["raw"].encode("utf-8")).hexdigest()
    host["count"] = len(reports)
    host["issues"] = []
    host["unknowns"] = [LIMITATIONS[3]]
    commit = host["commit"]
    if not re.fullmatch(r"[0-9a-fA-F]{7,40}", commit):
        host["issues"].append("compiled AGC commit is unavailable or malformed")
    elif expected_commit is not None and not expected_commit.lower().startswith(commit.lower()):
        host["issues"].append("compiled AGC commit does not match the requested arm")
    if host["gpu"]["device"] == "none selected":
        host["issues"].append("invocation selected no GPU")
    for key in ("device", "driver", "driver_info", "driver_version", "driver_version_raw"):
        if host["gpu"].get(key) in (None, "unknown", "unavailable"):
            host["unknowns"].append(f"selected GPU {key} is unavailable")
    for key, value in host["system"].items():
        if value == "unavailable":
            host["unknowns"].append(f"host system {key} is unavailable")
    if host["system"]["cpu_gate"].startswith("failed"):
        host["issues"].append("host CPU requirements failed")
    if len(reports) > 1:
        host["unknowns"].append("identical host reports were emitted more than once; emitter PID is not recorded")
    return host


def _record_skipped_memory(native, issues):
    skipped_bytes = native.get("skipped_bytes", 0)
    if type(skipped_bytes) is not int or not 0 <= skipped_bytes <= (1 << 64) - 1:
        raise ValueError("native replay skipped_bytes must be a nonnegative integer")
    issue = "native replay skipped memory ranges"
    if (skipped_bytes or native.get("skipped_mib")) and issue not in issues:
        issues.append(issue)


def load_native_result(stdout):
    try:
        return load_replay_json(stdout)
    except ValueError:
        if isinstance(stdout, bytes):
            source = stdout.decode("utf-8")
        elif isinstance(stdout, str):
            source = stdout
        else:
            raise ValueError("native replay stdout must be UTF-8 text or bytes")
        if len(source.encode("utf-8")) > MAX_JSON_BYTES:
            raise ValueError("native replay stdout exceeds its byte limit")
        candidates = [line for line in source.splitlines() if line.lstrip().startswith("{")]
        if len(candidates) != 1:
            raise ValueError("native replay stdout must contain exactly one result JSON object")
        return load_replay_json(candidates[0])


def parse_replay_result(stdout, stderr="", expected_commit=None, repeat=1):
    result = {"native": None, "host": None, "issues": [], "unknowns": list(LIMITATIONS)}
    try:
        native = load_native_result(stdout)
        if not isinstance(native, dict):
            raise ValueError("native replay result must be one JSON object")
        for key in INTEGER_FIELDS:
            if type(native.get(key)) is not int or not 0 <= native[key] <= (1 << 64) - 1:
                raise ValueError(f"native replay {key} must be a nonnegative integer")
        for key in NUMBER_FIELDS:
            if type(native.get(key)) not in (int, float) or not 0 <= native[key] <= MAX_REPLAY_MEASUREMENT:
                raise ValueError(f"native replay {key} must be a finite nonnegative number")
        if not 0 <= native["pixels_identical"] <= 1:
            raise ValueError("pixels_identical must be between zero and one")
        if type(native.get("max_channel_diff")) is not int or not 0 <= native["max_channel_diff"] <= 255:
            raise ValueError("max_channel_diff must be an integer between zero and 255")
        frame_ms = native.get("frame_ms")
        if not isinstance(frame_ms, dict):
            raise ValueError("native replay frame_ms must be an object")
        for key in ("p50", "p90", "max"):
            if type(frame_ms.get(key)) not in (int, float) or not 0 <= frame_ms[key] <= MAX_REPLAY_MEASUREMENT:
                raise ValueError(f"frame_ms.{key} must be a finite nonnegative number")
        if not frame_ms["p50"] <= frame_ms["p90"] <= frame_ms["max"]:
            raise ValueError("frame_ms percentiles are out of order")
        each = frame_ms.get("each")
        if not isinstance(each, list) or len(each) > MAX_FRAMES or any(type(value) is not int or not 0 <= value <= (1 << 63) - 1 for value in each):
            raise ValueError("frame_ms.each must be bounded nonnegative whole milliseconds")
        passes = native.get("passes")
        if not isinstance(passes, list) or not 1 <= len(passes) <= 1000:
            raise ValueError("native replay passes must be a bounded nonempty array")
        for entry in passes:
            if not isinstance(entry, dict):
                raise ValueError("native replay pass must be an object")
            for key in ("frames", "pace_timeouts", "synthesized"):
                if type(entry.get(key)) is not int or not 0 <= entry[key] <= (1 << 64) - 1:
                    raise ValueError(f"pass.{key} must be a nonnegative integer")
            for key in ("replay_s", "p50"):
                if type(entry.get(key)) not in (int, float) or not 0 <= entry[key] <= MAX_REPLAY_MEASUREMENT:
                    raise ValueError(f"pass.{key} must be a finite nonnegative number")
        measured = passes[1:] if len(passes) > 1 else passes
        frames = sum(entry["frames"] for entry in measured)
        intervals = sum(max(0, entry["frames"] - 1) for entry in measured)
        if frames != native["frames"] or intervals != len(each):
            raise ValueError("native replay pass/frame counts disagree")
        _record_skipped_memory(native, result["issues"])
        result["native"] = native
        for key in ("stale_registrations", "failed_registrations", "pace_timeouts", "of_them_synthesized", "unfinished"):
            if native[key]:
                result["issues"].append(f"native replay {key} is nonzero ({native[key]})")
        if repeat == 1 and len(passes) != 1:
            result["issues"].append("native replay used multiple passes instead of a fresh process with repeat 1")
        elif len(passes) != repeat:
            result["issues"].append(f"native replay completed {len(passes)} of {repeat} requested passes")
        if not each:
            result["issues"].append("native replay has fewer than two ready frames in every measured pass; frame percentiles are unavailable")
        if native["replay_s"] == 0:
            result["unknowns"].append("rounded replay duration is zero; throughput cannot be independently recomputed")
            result["issues"].append("native replay duration is not positive")
        if native["fps"] == 0:
            result["issues"].append("native replay throughput is not positive")
        if native["frames_compared"] == 0:
            result["unknowns"].append("no display reference was compared; pixel fidelity is unavailable")
            result["issues"].append("native replay has no compared display reference")
        elif native["pixels_identical"] < 1 or native["max_channel_diff"]:
            result["issues"].append("replayed display buffers differ from capture references; temporal effects may contribute")
        if native["released_waits"] or native["of_them_from_earlier_writes"]:
            result["unknowns"].append("replay released waits; the captured title's original scheduling is not reproduced")
        if any(entry["pace_timeouts"] or entry["synthesized"] for entry in passes):
            result["issues"].append("a native replay pass reported pacing timeouts or synthesized releases")
    except (ValueError, TypeError, OverflowError) as error:
        result["issues"].append(f"native replay result: {error}")
    try:
        host = parse_replay_host_report(stderr, expected_commit)
        result["host"] = host
        result["issues"].extend(host["issues"])
        result["unknowns"].extend(host["unknowns"])
    except (ValueError, TypeError, UnicodeError) as error:
        result["issues"].append(f"invocation host report: {error}")
    if isinstance(stderr, str) and "the capture is truncated" in stderr:
        result["issues"].append("native replay reported a truncated capture")
    diagnostics = (stream[:MAX_LOG_BYTES].decode("utf-8", errors="replace") if isinstance(stream, bytes)
                   else stream[:MAX_LOG_BYTES] if isinstance(stream, str) else ""
                   for stream in (stdout, stderr))
    if any(re.search(r"(?:Validation Error|VUID-[A-Za-z0-9_-]+|SYNC-HAZARD-[A-Za-z0-9_-]+)", stream) for stream in diagnostics):
        result["issues"].append("Vulkan validation diagnostics were recorded; inspect the raw stdout/stderr logs")
    result["issues"] = list(dict.fromkeys(result["issues"]))
    result["unknowns"] = list(dict.fromkeys(result["unknowns"]))
    return result


def _pass_rate(entry, total, count, scale):
    total = entry.get(total)
    count = entry.get(count)
    if type(total) not in (int, float) or type(count) is not int or not 0 <= total <= MAX_REPLAY_MEASUREMENT or count <= 0:
        return None
    return total * scale / count


def warm_pass_summary(native):
    passes = native.get("passes") if isinstance(native, dict) else None
    if not isinstance(passes, list) or not passes or any(not isinstance(entry, dict) for entry in passes):
        raise ValueError("native replay result has no passes")
    warm = passes[1:] if len(passes) > 1 else passes
    result = {"passes": len(passes), "warm_passes": len(warm), "first_pass_excluded": len(passes) > 1}
    for key, total, count, scale in (
            ("ms_per_frame", "replay_s", "frames", 1000.0),
            ("gpu_ms_per_frame", "gpu_busy_ms", "frames", 1.0),
            ("us_per_draw", "draw_packet_ms", "draws", 1000.0),
            ("us_per_dispatch", "dispatch_packet_ms", "dispatches", 1000.0)):
        values = [_pass_rate(entry, total, count, scale) for entry in warm]
        result[key] = None if None in values else statistics.median(values)
    for key in ("draws", "dispatches"):
        values = [_pass_rate(entry, key, "frames", 1.0) for entry in warm]
        result[key + "_per_frame"] = None if None in values else statistics.median(values)
    return result


def warm_pass_summary_line(native):
    summary = warm_pass_summary(native)
    shown = lambda value, digits: "unavailable" if value is None else f"{value:.{digits}f}"
    first = 2 if summary["first_pass_excluded"] else 1
    return (f"passes {first}-{summary['passes']} median: {shown(summary['ms_per_frame'], 3)} ms per frame, "
            f"GPU {shown(summary['gpu_ms_per_frame'], 3)} ms per frame, "
            f"{shown(summary['us_per_draw'], 2)} us per draw ({shown(summary['draws_per_frame'], 1)} per frame), "
            f"{shown(summary['us_per_dispatch'], 2)} us per dispatch ({shown(summary['dispatches_per_frame'], 1)} per frame)")


def replay_tree_manifest(root, max_bytes=MAX_TREE_BYTES, max_files=MAX_TREE_FILES, *, exclude=()):
    if type(max_bytes) is not int or max_bytes < 0 or type(max_files) is not int or max_files < 1:
        raise ValueError("tree limits must be nonnegative bytes and positive file count")
    if not isinstance(exclude, (tuple, list, set)) or any(not isinstance(path, str) or not path or PurePosixPath(path).is_absolute() or any(part in ("", ".", "..") for part in path.split("/")) or ":" in path or "\\" in path for path in exclude):
        raise ValueError("tree exclusions must be relative paths")
    supplied = Path(root)
    if ".." in supplied.parts:
        raise ValueError("tree root may not contain parent traversal")
    root = Path(os.path.abspath(supplied))
    share = root.drive.replace("\\", "/").casefold()
    wsl_share = os.name == "nt" and share.startswith((
        "//wsl.localhost/", "//wsl$/", "//?/unc/wsl.localhost/", "//?/unc/wsl$/",
    ))

    def file_signature(info):
        if os.name == "nt":
            mode = info.st_mode & ~0o111
            changed = None if wsl_share else getattr(info, "st_birthtime_ns", None)
        else:
            mode = info.st_mode
            changed = info.st_ctime_ns
        return info.st_dev, info.st_ino, mode, info.st_size, info.st_mtime_ns, changed

    ancestors = {}
    for path in (root, *root.parents):
        info = path.lstat()
        if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & 0x400 or not stat.S_ISDIR(info.st_mode):
            raise ValueError(f"tree root has an alias or non-directory ancestor: {path}")
        ancestors[path] = (info.st_dev, info.st_ino, info.st_mode)
    observed = {}
    manifest = []
    for phase in (0, 1):
        pending = [root]
        current = {}
        identities = set()
        portable_names = set()
        total = 0
        files = 0
        while pending:
            directory = pending.pop()
            info = directory.lstat()
            if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & 0x400 or not stat.S_ISDIR(info.st_mode):
                raise ValueError(f"tree contains an aliased directory: {directory}")
            relative = directory.relative_to(root).as_posix()
            directory_changed = None if wsl_share else info.st_ctime_ns
            current[relative] = (info.st_dev, info.st_ino, info.st_mode, info.st_size, info.st_mtime_ns, directory_changed)
            identity = (info.st_dev, info.st_ino)
            if identity in identities:
                raise ValueError("tree contains duplicate directory identities")
            identities.add(identity)
            entries = []
            with os.scandir(directory) as scan:
                for entry in scan:
                    entries.append(entry)
                    if len(current) + len(entries) + len(pending) > max_files * 2 + 1000:
                        raise ValueError("tree exceeds its entry limit")
            for entry in sorted(entries, key=lambda item: item.name):
                path = Path(entry.path)
                relative = path.relative_to(root).as_posix()
                if any(ord(character) < 32 for character in relative) or ":" in relative or "\\" in relative:
                    raise ValueError("tree contains an unsupported relative filename")
                if relative.casefold() in portable_names:
                    raise ValueError("tree contains aliased relative filenames")
                portable_names.add(relative.casefold())
                info = path.lstat()
                if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & 0x400:
                    raise ValueError(f"tree contains a symbolic link or reparse point: {relative}")
                if stat.S_ISDIR(info.st_mode):
                    pending.append(path)
                    continue
                if not stat.S_ISREG(info.st_mode) or info.st_nlink != 1:
                    raise ValueError(f"tree contains a nonregular or hardlinked file: {relative}")
                identity = (info.st_dev, info.st_ino)
                if identity in identities:
                    raise ValueError("tree contains duplicate file identities")
                identities.add(identity)
                files += 1
                total += info.st_size
                if files > max_files or total > max_bytes:
                    raise ValueError("tree exceeds its file or byte limit")
                signature = file_signature(info)
                current[relative] = signature
                if phase == 0 or wsl_share:
                    flags = os.O_RDONLY | getattr(os, "O_BINARY", 0) | getattr(os, "O_NOFOLLOW", 0)
                    descriptor = os.open(path, flags)
                    with os.fdopen(descriptor, "rb") as stream:
                        before = os.fstat(stream.fileno())
                        if file_signature(before) != signature:
                            raise ValueError(f"tree file changed before hashing: {relative}")
                        if wsl_share:
                            current[relative] += (before.st_ctime_ns,)
                        if phase != 0:
                            continue
                        digest = hashlib.sha256()
                        size = 0
                        while block := stream.read(1024 * 1024):
                            size += len(block)
                            if size > info.st_size or size > max_bytes:
                                raise ValueError(f"tree file grew during hashing: {relative}")
                            digest.update(block)
                        after = os.fstat(stream.fileno())
                    if size != info.st_size or after.st_ctime_ns != before.st_ctime_ns or file_signature(after) != signature:
                        raise ValueError(f"tree file changed during hashing: {relative}")
                    manifest.append({"path": relative, "bytes": size, "sha256": digest.hexdigest()})
        if phase == 0:
            observed = current
        elif current != observed:
            raise ValueError("tree changed while its manifest was created")
    for path, expected in ancestors.items():
        info = path.lstat()
        if getattr(info, "st_file_attributes", 0) & 0x400 or (info.st_dev, info.st_ino, info.st_mode) != expected:
            raise ValueError("tree ancestor changed while its manifest was created")
    return sorted((row for row in manifest if row["path"] not in exclude), key=lambda row: row["path"])


def verify_replay_bundle(root, manifest, *, exclude=(), max_bytes=MAX_TREE_BYTES, max_files=MAX_TREE_FILES):
    if not isinstance(manifest, list) or len(manifest) > max_files:
        raise ValueError("bundle manifest must be a bounded array")
    expected = {}
    for row in manifest:
        if not isinstance(row, dict) or set(row) != {"path", "bytes", "sha256"}:
            raise ValueError("bundle manifest entry is malformed")
        path = row["path"]
        if not isinstance(path, str) or not path or PurePosixPath(path).is_absolute() or any(part in ("", ".", "..") for part in path.split("/")) or ":" in path or "\\" in path:
            raise ValueError("bundle manifest path is not a relative regular path")
        if path in expected or type(row["bytes"]) is not int or row["bytes"] < 0 or not isinstance(row["sha256"], str) or not re.fullmatch(r"[0-9a-f]{64}", row["sha256"]):
            raise ValueError("bundle manifest has duplicate paths or invalid file evidence")
        expected[path] = row
    if not isinstance(exclude, (tuple, list, set)) or any(not isinstance(path, str) or not path or PurePosixPath(path).is_absolute() or any(part in ("", ".", "..") for part in path.split("/")) or ":" in path or "\\" in path for path in exclude):
        raise ValueError("bundle exclusions must be relative paths")
    actual = replay_tree_manifest(root, max_bytes=max_bytes, max_files=max_files)
    actual = {row["path"]: row for row in actual if row["path"] not in exclude}
    expected = {path: row for path, row in expected.items() if path not in exclude}
    if actual != expected:
        raise ValueError("bundle files differ from their pinned manifest")
    return True


def comparison_metric(native, key):
    if key == "p50_ms":
        frame_ms = native.get("frame_ms")
        value = frame_ms.get("p50") if isinstance(frame_ms, dict) and isinstance(frame_ms.get("each"), list) and frame_ms["each"] else None
    elif key in WARM_METRICS:
        passes = native.get("passes")
        try:
            value = warm_pass_summary(native)[WARM_METRICS[key]] if isinstance(passes, list) and len(passes) > 1 else None
        except ValueError:
            value = None
    else:
        value = native.get(key)
    return value if type(value) in (int, float) and 0 <= value <= MAX_REPLAY_MEASUREMENT else None


def comparison_host_context(host):
    if not isinstance(host, dict) or not all(isinstance(host.get(key), dict) for key in ("system", "gpu")):
        return None
    return {section: {key: host[section].get(key) for key in keys} for section, keys in (
        ("system", ("os", "cpu", "cpu_threads", "memory_mib")),
        ("gpu", ("device", "vendor_id", "device_id", "driver", "driver_info", "driver_version_raw", "vulkan_api")))}


def _comparison_median(values):
    if not values:
        return None
    ordered = sorted(values)
    middle = len(ordered) // 2
    if len(ordered) % 2:
        return ordered[middle]
    return float((Fraction(str(ordered[middle - 1])) + Fraction(str(ordered[middle]))) / 2)


def _comparison_delta(before, after):
    if before is None or after is None:
        return None, None
    baseline = Fraction(str(before))
    difference = Fraction(str(after)) - baseline
    change = int(difference) if isinstance(before, int) and isinstance(after, int) else float(difference)
    if not before or not after:
        return change, None
    try:
        return change, float(100 * difference / baseline)
    except OverflowError:
        return change, None


def _comparison_metric_cell(metric, healthy_trials):
    if metric["median"] is None:
        return "unavailable"
    median, low, high = (str(metric[key]).removesuffix(".0") for key in ("median", "min", "max"))
    sample = f" (n={metric['n']})" if metric["n"] < healthy_trials else ""
    return f"{median} [{low}, {high}]{sample}"


def _comparison_percent_cell(value):
    if value is None:
        return "unavailable"
    if value == -100:
        return "≈-100%"
    rounded = f"{value:+.3g}"
    return f"{value:+}%" if rounded == "-100" else f"{rounded}%"


def _comparison_text(value):
    text = value.strip().replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
    text = text.replace("\r", " ").replace("\n", " ")
    text = re.sub(r"([\\|`*_\[\]~]|^[#+-])", r"\\\1", text)
    return re.sub(r"^(\d+)([.)])(?=\s|$)", r"\1\\\2", text)


def replay_comparison_report(report, markdown=False):
    if not isinstance(report, dict) or report.get("format") != "aps5-frame-replay-comparison/1" or not isinstance(report.get("runs"), list):
        raise ValueError("expected aps5-frame-replay-comparison/1 with runs")
    result = copy.deepcopy(report)
    inputs = result.get("inputs", {})
    if not isinstance(inputs, dict):
        raise ValueError("comparison inputs must be an object")
    for name in ("issues", "unknowns", "notes"):
        if not isinstance(result.get(name, []), list) or any(not isinstance(item, str) for item in result.get(name, [])):
            raise ValueError(f"comparison {name} must be an array of text")
    for row in result["runs"]:
        if not isinstance(row, dict) or row.get("arm") not in ("baseline", "candidate") or row.get("phase") not in ("warmup", "trial"):
            raise ValueError("comparison run arm or phase is malformed")
        if type(row.get("iteration")) is not int or row["iteration"] < 0:
            raise ValueError("comparison run iteration must be nonnegative")
        if row.get("returncode") is not None and type(row["returncode"]) is not int:
            raise ValueError("comparison returncode must be an integer or null")
        if any(type(row.get(key)) is not bool for key in ("timed_out", "log_limit")):
            raise ValueError("comparison run outcome flags must be booleans")
        assessment = row.get("assessment")
        if not isinstance(assessment, dict) or not isinstance(assessment.get("issues"), list) or not isinstance(assessment.get("unknowns"), list):
            raise ValueError("comparison run assessment is malformed")
        if any(not isinstance(item, str) for key in ("issues", "unknowns") for item in assessment[key]):
            raise ValueError("comparison assessment diagnostics must be text")
        native = assessment.get("native")
        if isinstance(native, dict):
            _record_skipped_memory(native, assessment["issues"])
    observations = {}
    healthy = {}
    for arm in ("baseline", "candidate"):
        runs = [row for row in result["runs"] if row.get("arm") == arm and row.get("phase") == "trial"]
        eligible = [row for row in runs if row.get("returncode") == 0 and not row.get("timed_out") and not row.get("log_limit") and isinstance(row.get("assessment"), dict) and not row["assessment"].get("issues") and isinstance(row["assessment"].get("native"), dict)]
        healthy[arm] = eligible
        metrics = {}
        for key in METRICS:
            values = []
            for row in eligible:
                value = comparison_metric(row["assessment"]["native"], key)
                if value is not None:
                    values.append(value)
            metrics[key] = {"n": len(values), "median": _comparison_median(values),
                            "min": min(values) if values else None, "max": max(values) if values else None}
        observations[arm] = {"attempted_trials": len(runs), "healthy_trials": len(eligible), "metrics": metrics}
    recipe = result.get("recipe", {})
    arms = recipe.get("arms", {}) if isinstance(recipe, dict) else {}
    settings = [arms.get(arm) for arm in ("baseline", "candidate")] if isinstance(arms, dict) else [None, None]
    shared = recipe.get("environment", {}) if isinstance(recipe, dict) else None
    same_settings = isinstance(shared, dict) and all(
        isinstance(arm, dict) and isinstance(arm.get("environment"), dict) for arm in settings)
    if same_settings:
        baseline, candidate = ({**shared, **arm["environment"]} for arm in settings)
        same_settings = baseline == candidate and all(
            settings[0].get(key) == settings[1].get(key) for key in ("replay", "library_dirs", "commit"))
    self_baseline = bool(inputs.get("baseline")) and inputs.get("baseline") == inputs.get("candidate") and same_settings
    result["observations"] = observations
    result["self_baseline"] = self_baseline
    pairs = []
    trials = [row for row in result["runs"] if row["phase"] == "trial"]
    for iteration in sorted({row["iteration"] for row in trials}):
        pair = {"iteration": iteration, "issues": [], "metrics": {}}
        members = {}
        for arm in ("baseline", "candidate"):
            found = [row for row in trials if row["iteration"] == iteration and row["arm"] == arm]
            if len(found) != 1 or found[0] not in healthy[arm]:
                pair["issues"].append(f"{arm} does not have exactly one healthy completed trial")
            else:
                members[arm] = found[0]
        if result.get("complete") is not True or result.get("issues"):
            pair["issues"].append("comparison is incomplete or has global evidence issues")
        if len(members) == 2:
            contexts = []
            for member in members.values():
                context = comparison_host_context(member["assessment"].get("host"))
                if context is None:
                    pair["issues"].append("observed invocation host context is unavailable")
                    continue
                contexts.append(context)
            if len(contexts) == 2 and contexts[0] != contexts[1]:
                pair["issues"].append("observed invocation host contexts differ")
            for key in METRICS:
                before, after = (comparison_metric(members[arm]["assessment"]["native"], key)
                                 for arm in ("baseline", "candidate"))
                change, percentage = (None, None) if pair["issues"] else _comparison_delta(before, after)
                pair["metrics"][key] = {"baseline": before, "candidate": after,
                                         "change": change, "change_pct": percentage}
        pairs.append(pair)
    result["pairs"] = pairs
    paired = {}
    for key in METRICS:
        values = [pair["metrics"][key]["change_pct"] for pair in pairs if key in pair["metrics"] and pair["metrics"][key]["change_pct"] is not None]
        paired[key] = {"n": len(values), "median_change_pct": _comparison_median(values),
                       "min_change_pct": min(values) if values else None, "max_change_pct": max(values) if values else None}
    result["paired_observations"] = paired
    result["notes"] = list(dict.fromkeys([*result.get("notes", []), *LIMITATIONS,
                                         "Only healthy completed trial records contribute; omitted and failed attempts remain in runs.",
                                         "A relative change is unavailable when rounded metrics are nonpositive, missing or cannot be represented finitely.",
                                         "Self-baselines characterize observed repeatability, not a software speedup." if self_baseline else "Different artifact manifests do not by themselves prove different source behavior."]))
    unknown_runs = {}
    for row in result["runs"]:
        label = f"{row['arm']} {row['phase']} {row['iteration']}"
        for item in row["assessment"]["unknowns"]:
            if item not in result["notes"]:
                unknown_runs.setdefault(item, []).append(label)
    result["unknowns"] = list(dict.fromkeys([*result.get("unknowns", []),
                                            *[f"{item} (runs: {', '.join(labels)})" for item, labels in unknown_runs.items()]]))
    if not markdown:
        return result
    lines = ["# Frame replay observations", "", f"Self-baseline: {'yes' if self_baseline else 'no'}.", "",
             "| Arm | Completed healthy / attempted trials | Replay seconds median [min, max] | Replay throughput median [min, max] | Ready-frame p50 ms median [min, max] | Warm ms per frame median [min, max] | Warm GPU ms per frame median [min, max] |",
             "| --- | --- | --- | --- | --- | --- | --- |"]
    for arm, observation in observations.items():
        cells = [_comparison_metric_cell(metric, observation["healthy_trials"]) for metric in observation["metrics"].values()]
        lines.append(f"| {arm} | {observation['healthy_trials']} / {observation['attempted_trials']} | " + " | ".join(cells) + " |")
    lines.extend(["", "| Run | Arm | Phase | Iteration | Exit | Evidence issues |", "| --- | --- | --- | --- | --- | --- |"])
    for index, row in enumerate(result["runs"], 1):
        code = row.get("returncode")
        status = str(code) if code is not None else "unavailable"
        if row["timed_out"]:
            status += " (timeout)"
        if row["log_limit"]:
            status += " (log limit)"
        issues = "; ".join(row["assessment"]["issues"]) or "none recorded"
        lines.append(f"| {index} | {row['arm']} | {row['phase']} | {row['iteration']} | {status} | {_comparison_text(issues)} |")
    lines.extend(["", "| Trial pair | Replay seconds change | Throughput change | Ready-frame p50 change | Warm ms per frame change | Warm GPU ms per frame change | Evidence issues |",
                  "| --- | --- | --- | --- | --- | --- | --- |"])
    for pair in pairs:
        cells = []
        for key in METRICS:
            value = pair["metrics"].get(key, {}).get("change_pct")
            cells.append(_comparison_percent_cell(value))
        lines.append(f"| {pair['iteration']} | " + " | ".join(cells) + " | " + _comparison_text("; ".join(pair["issues"]) or "none recorded") + " |")
    for label in ("issues", "unknowns", "notes"):
        lines.extend(["", f"{label.capitalize()}:", ""])
        lines.extend(f"- {_comparison_text(value)}" for value in result.get(label, []))
    return "\n".join(lines) + "\n"


def main(argv=None):
    parser = argparse.ArgumentParser(description="Summarize the passes after the first of one agc_frame_replay result.")
    parser.add_argument("result", type=Path, help="saved replay stdout (UTF-8 or BOM-marked UTF-16)")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)
    try:
        with args.result.open("rb") as stream:
            saved = stream.read(MAX_JSON_BYTES + 1)
        if len(saved) > MAX_JSON_BYTES:
            raise ValueError("native replay stdout exceeds its byte limit")
        if saved.startswith((codecs.BOM_UTF16_LE, codecs.BOM_UTF16_BE)):
            stdout = saved.decode("utf-16")
        else:
            stdout = saved.removeprefix(codecs.BOM_UTF8)
        native = load_native_result(stdout)
        if not isinstance(native, dict):
            raise ValueError("native replay result must be one JSON object")
        print(json.dumps(warm_pass_summary(native)) if args.json else warm_pass_summary_line(native))
        return 0
    except (OSError, ValueError) as error:
        print(f"frame_replay_report: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
