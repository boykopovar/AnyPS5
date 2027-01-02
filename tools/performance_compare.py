import argparse
import errno
from fractions import Fraction
import io
import json
import math
import os
import re
import struct
import sys
from pathlib import Path


CONTEXT = ("gpu", "driver", "os", "resolution")
OPTIONAL_STRINGS = ("cpu", "title_id", "title", "content_version")
OPTIONAL_INTEGERS = ("cpu_threads", "memory_mib")
PERCENTILES = ("p50", "p90", "p99", "max")
GRAPHICS_LABELS = {
    "render_passes": "render passes",
    "continued_draws": "continued draws",
    "barriers": "barriers",
    "merged_barriers": "merged barriers",
    "copies": "copies",
    "copy_mib": "copy MiB",
}


def number(value, name):
    try:
        valid = type(value) in (int, float) and math.isfinite(value) and value >= 0
    except OverflowError:
        valid = False
    if not valid:
        raise ValueError(f"{name} must be a finite, non-negative number")
    return value


def unsigned_count(value, name, bits=64, minimum=0):
    if type(value) is not int or not minimum <= value < 1 << bits:
        raise ValueError(f"{name} must be an unsigned {bits}-bit integer of at least {minimum}")


def validate_trace_drops(summary):
    if type(summary.get("trace_dropped")) is not bool:
        raise ValueError("trace_dropped must be a boolean")
    if "trace_dropped_threads" in summary:
        threads = summary["trace_dropped_threads"]
        if not isinstance(threads, dict):
            raise ValueError("trace_dropped_threads must be an object")
        for name, thread in threads.items():
            if not isinstance(thread, dict):
                raise ValueError(f"trace_dropped_threads.{name} must be an object")
            if "totals_full" in thread and type(thread["totals_full"]) is not bool:
                raise ValueError(f"trace_dropped_threads.{name}.totals_full must be a boolean")
            if "events_lost" in thread and (type(thread["events_lost"]) is not int or thread["events_lost"] < 0):
                raise ValueError(f"trace_dropped_threads.{name}.events_lost must be a non-negative integer")
            if not summary["trace_dropped"] and (thread.get("events_lost", 0) or thread.get("totals_full", False)):
                raise ValueError(f"trace_dropped_threads.{name} disagrees with trace_dropped")


def validate(summary):
    for key in ("commit", "trace", *CONTEXT):
        if not isinstance(summary.get(key), str):
            raise ValueError(f"{key} must be a string")
    for key in OPTIONAL_STRINGS:
        if key in summary and not isinstance(summary[key], str):
            raise ValueError(f"{key} must be a string")
    for key in OPTIONAL_INTEGERS:
        if key in summary:
            unsigned_count(summary[key], key, 32 if key == "cpu_threads" else 64)
    validate_trace_drops(summary)
    if "dirty" not in summary or (summary["dirty"] is not None and type(summary["dirty"]) is not bool):
        raise ValueError("dirty must be a boolean or null")
    env = summary.get("env")
    if not isinstance(env, dict) or any(not isinstance(v, str) for v in env.values()):
        raise ValueError("env must map names to strings")
    window = summary.get("window")
    if not isinstance(window, dict) or not isinstance(window.get("spec"), str):
        raise ValueError("window must contain a string spec")
    if number(window.get("ms"), "window.ms") == 0:
        raise ValueError("window.ms must be positive")
    unsigned_count(window.get("first_present"), "window.first_present")
    unsigned_count(summary.get("presents"), "presents", minimum=1)
    frames = summary.get("frame_ms")
    if not isinstance(frames, dict):
        raise ValueError("frame_ms must be an object")
    values = [number(frames.get(key), f"frame_ms.{key}") for key in PERCENTILES]
    if values != sorted(values):
        raise ValueError("frame_ms must satisfy p50 <= p90 <= p99 <= max")
    number(summary.get("gpu_busy_ms_per_present"), "gpu_busy_ms_per_present")
    if "process_cpu_ms_per_present" in summary:
        number(summary["process_cpu_ms_per_present"], "process_cpu_ms_per_present")
    if "thread_cpu_ms_per_present" in summary:
        threads = summary["thread_cpu_ms_per_present"]
        if not isinstance(threads, dict):
            raise ValueError("thread_cpu_ms_per_present must be an object")
        for name, value in threads.items():
            number(value, f"thread_cpu_ms_per_present.{name}")
    workers = summary.get("worker_busy_pct")
    if not isinstance(workers, dict):
        raise ValueError("worker_busy_pct must be an object")
    for name, value in workers.items():
        number(value, f"worker_busy_pct.{name}")
    for field, phases in (("top_phases_ms_per_frame", summary.get("top_phases_ms_per_frame")),
                          ("phase_totals_ms", summary.get("phase_totals_ms", {}))):
        if not isinstance(phases, dict):
            raise ValueError(f"{field} must be an object")
        for name, value in phases.items():
            number(value, f"{field}.{name}")
    for field in ("graphics_track", "owned_draw_counts", "owned_storage_counts"):
        counters = summary.get(field, {})
        if not isinstance(counters, dict) or any(not isinstance(name, str) for name in counters):
            raise ValueError(f"{field} must map names to unsigned 64-bit integers")
        for name, value in counters.items():
            unsigned_count(value, f"{field}.{name}")
    if not summary["trace_dropped"] and unbound_counts(summary):
        raise ValueError("unbound counts disagree with trace_dropped")
    return summary


def unique_json_object(pairs):
    result = {}
    for name, value in pairs:
        if name in result:
            raise ValueError(f"duplicate JSON field: {name!r}")
        result[name] = value
    return result


def check_finite_json(record):
    pending = list(record.values())
    while pending:
        value = pending.pop()
        if isinstance(value, dict):
            pending.extend(value.values())
        elif isinstance(value, list):
            pending.extend(value)
        elif isinstance(value, float) and not math.isfinite(value):
            raise ValueError("summary contains a non-finite JSON number")


def load_summary(path, trace=None, *, summary_line=None):
    selected = None
    count = 0
    try:
        with Path(path).open(encoding="utf-8-sig") as source:
            for line_number, line in enumerate(source, 1):
                if not line.strip():
                    continue
                try:
                    record = json.loads(line, object_pairs_hook=unique_json_object)
                    if not isinstance(record, dict):
                        raise ValueError("summary must be an object")
                except (ValueError, RecursionError) as error:
                    raise ValueError(f"{path}:{line_number}: {error}") from error
                if summary_line is not None:
                    matches = line_number == summary_line
                else:
                    matches = trace is None or record.get("trace") == trace
                if matches:
                    count += 1
                    if count == 1:
                        selected = (line_number, record)
    except UnicodeDecodeError as error:
        raise ValueError(f"{path}: {error}") from error
    if count != 1:
        if summary_line is not None:
            raise ValueError(f"{path}:{summary_line}: expected a summary on this line")
        selection = f" matching trace {trace!r}" if trace is not None else ""
        raise ValueError(f"{path}: expected one summary{selection}, found {count}; "
                         "select a unique trace with --baseline-trace/--candidate-trace "
                         "or select a line with --baseline-line/--candidate-line")
    line_number, record = selected
    try:
        validate(record)
        check_finite_json(record)
        return record
    except ValueError as error:
        raise ValueError(f"{path}:{line_number}: {error}") from error


def delta(baseline, candidate):
    change = candidate - baseline if baseline is not None and candidate is not None else None
    percent = change / baseline * 100 if change is not None and baseline else None
    if change is not None and not math.isfinite(change):
        raise ValueError("metric difference is outside the finite numeric range")
    if percent is not None and not math.isfinite(percent):
        raise ValueError("metric percentage change is outside the finite numeric range")
    return {"baseline": baseline, "candidate": candidate, "change": change, "change_pct": percent}


def graphics_metrics(summary):
    track = summary.get("graphics_track")
    if track is None:
        return {name: None for name in GRAPHICS_LABELS}
    presents = summary["presents"]
    try:
        return {
            "render_passes": track.get("Graphics.RenderPass", 0) / presents,
            "continued_draws": track.get("Graphics.RenderPass.Continued", 0) / presents,
            "barriers": sum(value for name, value in track.items() if name.startswith("Graphics.Barrier.")) / presents,
            "merged_barriers": sum(value for name, value in track.items() if name.startswith("Graphics.BarrierMerged.")) / presents,
            "copies": track.get("Graphics.Copy", 0) / presents,
            "copy_mib": track.get("Graphics.Copy.bytes", 0) / presents / (1024 * 1024),
        }
    except OverflowError:
        raise ValueError("graphics track rate is outside the finite numeric range") from None


def phase_per_present(summary, name):
    total = summary.get("phase_totals_ms", {}).get(name)
    return total / summary["presents"] if total is not None else summary["top_phases_ms_per_frame"].get(name)


def unbound_counts(summary):
    counts = {"draw": summary.get("owned_draw_counts", {}).get("OwnedDraw.unbound", 0),
              "storage": summary.get("owned_storage_counts", {}).get("OwnedStorage.unbound", 0)}
    return {kind: count for kind, count in counts.items() if count}


def has_event_loss(summary):
    threads = summary.get("trace_dropped_threads", {}).values()
    explained = unbound_counts(summary) or any(thread.get("totals_full", False) for thread in threads)
    return summary["trace_dropped"] and (not explained or any(thread.get("events_lost", 0) for thread in threads))


def cpu_per_present(baseline, candidate):
    if not any(field in summary for summary in (baseline, candidate)
               for field in ("process_cpu_ms_per_present", "thread_cpu_ms_per_present")):
        return None
    before = baseline.get("thread_cpu_ms_per_present", {})
    after = candidate.get("thread_cpu_ms_per_present", {})
    return {"process": delta(baseline.get("process_cpu_ms_per_present"), candidate.get("process_cpu_ms_per_present")),
            "threads": {name: delta(before.get(name), after.get(name)) for name in sorted(before.keys() | after.keys())}}


def compare(baseline, candidate):
    metrics = {f"frame_ms.{key}": delta(baseline["frame_ms"][key], candidate["frame_ms"][key])
               for key in PERCENTILES}
    metrics["mean_frame_ms"] = delta(baseline["window"]["ms"] / baseline["presents"],
                                      candidate["window"]["ms"] / candidate["presents"])
    metrics["gpu_busy_ms_per_present"] = delta(baseline["gpu_busy_ms_per_present"], candidate["gpu_busy_ms_per_present"])
    before_phases = baseline["top_phases_ms_per_frame"]
    after_phases = candidate["top_phases_ms_per_frame"]
    phases = {}
    for name in sorted(before_phases.keys() | after_phases.keys()):
        if name in before_phases and name in after_phases:
            phases[name] = delta(before_phases[name], after_phases[name])
        else:
            phases[name] = delta(phase_per_present(baseline, name), phase_per_present(candidate, name))
    before_workers, after_workers = baseline["worker_busy_pct"], candidate["worker_busy_pct"]
    workers = {name: delta(before_workers.get(name), after_workers.get(name))
               for name in sorted(before_workers.keys() | after_workers.keys())}
    before_graphics = graphics_metrics(baseline)
    after_graphics = graphics_metrics(candidate)
    graphics = {name: delta(before_graphics[name], after_graphics[name]) for name in GRAPHICS_LABELS}
    contexts = []
    for summary in (baseline, candidate):
        context = {key: summary[key] for key in CONTEXT}
        context.update({key: summary[key] for key in (*OPTIONAL_STRINGS, *OPTIONAL_INTEGERS) if key in summary})
        context["window.spec"] = summary["window"]["spec"]
        if re.fullmatch(r"seconds [0-9]+:[0-9]+|summary_every [0-9]+", summary["window"]["spec"]) is None:
            context["window.first_present"] = summary["window"]["first_present"]
        context.update({f"env.{key}": value for key, value in summary["env"].items()
                        if key != "APS5_TRACE_DIR"})
        contexts.append(context)
    differences = {key: {"baseline": contexts[0].get(key), "candidate": contexts[1].get(key)}
                   for key in sorted(contexts[0].keys() | contexts[1].keys())
                   if contexts[0].get(key) != contexts[1].get(key)}
    notes = ["Compare captures from the same machine, title, content version and scene; matching recorded metadata cannot verify the physical machine or scene.",
             "Changes are candidate minus baseline. A negative frame-time change means a shorter frame interval.",
             "When a phase appears in only one top list, both captures use their recorded totals divided by presents when available.",
             "Worker busy changes are percentage points; change (%) is relative to the baseline. "
             "Workers are matched by their recorded names; a missing worker is unreported, not idle."]
    if any(values["baseline"] is not None or values["candidate"] is not None for values in graphics.values()):
        notes.append("Graphics-track rates are per present; a capture without a graphics track is unknown, not zero.")
    if differences:
        notes.append("Recorded configuration differs; these measurements do not isolate the code change.")
    for label, summary in (("baseline", baseline), ("candidate", candidate)):
        threads = summary.get("trace_dropped_threads", {})
        totals_full = any(thread.get("totals_full", False) for thread in threads.values())
        if totals_full:
            notes.append(f"{label}: phase totals are incomplete because a thread's totals table overflowed.")
        for kind, count in unbound_counts(summary).items():
            notes.append(f"{label}: {count} unbound {kind} counts could not be attributed.")
        if has_event_loss(summary):
            if totals_full:
                notes.append(f"{label}: trace events were dropped; the event trace is incomplete.")
            else:
                notes.append(f"{label}: trace events were dropped; the event trace omits some of the work included in phase totals.")
        if summary["dirty"] is not False:
            notes.append(f"{label}: source tree is dirty or its state is unknown; the commit alone does not identify the build.")
        missing = [key for key in (*CONTEXT, *OPTIONAL_STRINGS, *OPTIONAL_INTEGERS) if not summary.get(key)]
        if missing:
            notes.append(f"{label}: missing configuration: {', '.join(missing)}.")
    report = {"baseline": baseline, "candidate": candidate, "configuration_differences": differences,
              "metrics_ms": metrics, "top_phases_ms_per_frame": phases, "worker_busy_pct": workers,
              "graphics_track": graphics, "notes": notes}
    cpu = cpu_per_present(baseline, candidate)
    if cpu is not None:
        report["cpu_ms_per_present"] = cpu
    return report


FRAME_TIMING_INTERVAL_FIELD = re.compile(r"\bflip_interval_ms=(\S*)")
INTERVAL_TOKEN = re.compile(r"(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?")


def is_frame_timing_record(line):
    item = line.strip()
    return "[FrameTiming]" in item and not item.startswith(("#", "{"))


def load_frame_intervals(path, *, output_handle=None):
    text = Path(path).read_text(encoding="utf-8-sig")
    stripped = text.strip()
    if not stripped:
        raise ValueError(f"{path}: frame interval file is empty")
    raw_values = []
    replay = False
    parsed_whole_json = False
    if stripped[0] in "[{" and not stripped.startswith("[FrameTiming]"):
        try:
            payload = json.loads(stripped, object_pairs_hook=unique_json_object)
        except RecursionError as error:
            raise ValueError(f"{path}: {error}") from error
        except ValueError as error:
            if stripped[0] == "[":
                raise ValueError(f"{path}: {error}") from error
        else:
            parsed_whole_json = True
            if isinstance(payload, list):
                raw_values = payload
            elif isinstance(payload, dict):
                for key in ("frame_intervals_ms", "intervals_ms", "frame_ms", "interval_ms", "ms"):
                    if key in payload:
                        field = payload[key]
                        if isinstance(field, list):
                            raw_values = field
                        elif key == "frame_ms" and isinstance(field, dict) and isinstance(field.get("each"), list):
                            raw_values = field["each"]
                            replay = True
                        elif key in ("frame_ms", "interval_ms", "ms") and not isinstance(field, bool) and isinstance(field, (int, float)):
                            raw_values = [field]
                        else:
                            raise ValueError(f"{path}: {key} must be a JSON array")
                        break
                else:
                    raise ValueError(f"{path}: JSON object missing frame interval list")
            else:
                raise ValueError(f"{path}: expected JSON array or object")

    if output_handle is not None and parsed_whole_json:
        raise ValueError(f"{path}: --frame-output-handle requires a frame timing log")
    intervals = []

    def location(line_number):
        return path if line_number is None else f"{path}:{line_number}"

    def append_interval(value, line_number=None):
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            raise ValueError(f"{location(line_number)}: interval[{len(intervals)}] must be a number")
        try:
            val = float(value)
        except OverflowError:
            val = math.inf
        if not math.isfinite(val) or val < 0 or (val == 0 and not replay):
            bound = "non-negative" if replay else "positive"
            raise ValueError(f"{location(line_number)}: interval[{len(intervals)}] must be finite and {bound}")
        intervals.append(val)

    if not parsed_whole_json:
        lines = text.splitlines(keepends=True)
        if not text.endswith("\n"):
            tail = lines[-1].strip()
            cut_marker = tail and "[FrameTiming]".startswith(tail) and any(map(is_frame_timing_record, lines))
            if is_frame_timing_record(tail) or cut_marker:
                last_line = text.count("\n") + 1
                print(f"warning: {path}:{last_line}: skipped unterminated frame timing record", file=sys.stderr)
                lines.pop()
        next_line_number = 1
        for line in lines:
            line_number = next_line_number
            next_line_number += line.endswith("\n")
            item = line.strip()
            if not item or item.startswith("#"):
                continue
            if output_handle is not None:
                if not is_frame_timing_record(item):
                    raise ValueError(f"{path}:{line_number}: --frame-output-handle requires a frame timing log")
                handles = re.findall(r"(?:^|\s)output=(\S*)", item)
                if not handles:
                    continue
                handle = int(handles[0]) if len(handles) == 1 and re.fullmatch(r"[0-9]+", handles[0]) else -1
                if not 0 <= handle <= 0xffffffff:
                    raise ValueError(f"{path}:{line_number}: invalid frame timing output handle")
                if handle != output_handle:
                    continue
            if item.startswith("{"):
                try:
                    record = json.loads(item, object_pairs_hook=unique_json_object)
                except (ValueError, RecursionError) as error:
                    raise ValueError(f"{path}:{line_number}: {error}") from error
                if not isinstance(record, dict):
                    raise ValueError(f"{path}:{line_number}: expected JSON object")
                for key in ("frame_ms", "interval_ms", "ms"):
                    if key in record:
                        append_interval(record[key], line_number)
                        break
                else:
                    raise ValueError(f"{path}:{line_number}: missing interval field")
                continue
            if "[FrameTiming]" in item:
                fields = FRAME_TIMING_INTERVAL_FIELD.findall(item)
                if len(fields) > 1:
                    raise ValueError(f"{path}:{line_number}: more than one flip_interval_ms field")
                if fields:
                    token = fields[0]
                    value = float(token) if INTERVAL_TOKEN.fullmatch(token) else math.nan
                    if not math.isfinite(value) or value <= 0:
                        raise ValueError(f"{path}:{line_number}: invalid flip_interval_ms {token!r}")
                    append_interval(value, line_number)
                continue
            else:
                for token in re.split(r"[\s,]+", item):
                    if not token:
                        continue
                    try:
                        value = float(token)
                    except ValueError as error:
                        raise ValueError(f"{path}:{line_number}: invalid number {token!r}") from error
                    append_interval(value, line_number)
    else:
        for value in raw_values:
            append_interval(value)
    if not intervals:
        if output_handle is not None:
            raise ValueError(f"{path}: no frame intervals found for output handle {output_handle}")
        raise ValueError(f"{path}: no frame intervals found")
    return intervals


def summarize_frame_intervals(intervals_ms):
    values = []
    for index, value in enumerate(intervals_ms):
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            raise ValueError(f"interval[{index}] must be a number")
        val = float(value)
        if not math.isfinite(val) or val < 0:
            raise ValueError(f"interval[{index}] must be finite and non-negative")
        values.append(val)
    if not values:
        raise ValueError("intervals_ms must not be empty")
    ordered = sorted(values)
    count = len(ordered)
    total_ms = math.fsum(ordered)
    mean_ms = total_ms / count

    def pct(p):
        rank = min(count - 1, max(0, math.ceil(Fraction(str(p)) * count / 100) - 1))
        return ordered[rank]

    one_pct_count = max(1, (count + 99) // 100)
    slowest_mean_ms = math.fsum(ordered[-one_pct_count:]) / one_pct_count
    hitches_50ms = sum(1 for val in ordered if val >= 50.0)
    hitches_100ms = sum(1 for val in ordered if val >= 100.0)
    minutes = total_ms / 60000.0
    return {
        "count": count,
        "total_ms": total_ms,
        "mean_ms": mean_ms,
        "p50_ms": pct(50.0),
        "p90_ms": pct(90.0),
        "p95_ms": pct(95.0),
        "p99_ms": pct(99.0),
        "p99_9_ms": pct(99.9),
        "max_ms": ordered[-1],
        "one_pct_low_fps": 1000.0 / slowest_mean_ms if slowest_mean_ms else None,
        "one_pct_low_samples": one_pct_count,
        "hitches_50ms": hitches_50ms,
        "hitches_100ms": hitches_100ms,
        "hitches_50ms_per_min": hitches_50ms / minutes if minutes else None,
        "hitches_100ms_per_min": hitches_100ms / minutes if minutes else None,
    }


def compare_frame_intervals(baseline_ms, candidate_ms):
    baseline_summary = summarize_frame_intervals(baseline_ms)
    candidate_summary = summarize_frame_intervals(candidate_ms)
    deltas = {key: delta(baseline_summary[key], candidate_summary[key]) for key in baseline_summary}
    return {"baseline": baseline_summary, "candidate": candidate_summary, "deltas": deltas}


def _load_ppm_p6(data, path):
    index = 2
    tokens = []
    n = len(data)
    while len(tokens) < 3 and index < n:
        byte = data[index]
        if byte == 0x23:
            newline = data.find(b"\n", index)
            index = n if newline == -1 else newline + 1
            continue
        if byte in b" \t\r\n\f\v":
            index += 1
            continue
        start = index
        while index < n and data[index] not in b" \t\r\n\f\v#":
            index += 1
        tokens.append(data[start:index].decode("ascii"))
    if len(tokens) != 3:
        raise ValueError(f"{path}: truncated P6 PPM header")
    try:
        width, height, maxval = (int(tok) for tok in tokens)
    except ValueError as error:
        raise ValueError(f"{path}: invalid P6 PPM header dimensions") from error
    if width <= 0 or height <= 0 or maxval != 255:
        raise ValueError(f"{path}: unsupported PPM dimensions or maxval ({width}x{height}, maxval={maxval})")
    if index >= n or data[index] not in b" \t\r\n\f\v":
        raise ValueError(f"{path}: malformed P6 PPM header separator")
    index += 1
    expected = width * height * 3
    if n - index != expected:
        raise ValueError(f"{path}: expected {expected} RGB pixel bytes, got {n - index}")
    return width, height, bytes(data[index:])


def _load_bmp_rgb(data, path):
    if len(data) < 54:
        raise ValueError(f"{path}: truncated BMP header")
    pixel_offset = struct.unpack_from("<I", data, 10)[0]
    dib_size = struct.unpack_from("<I", data, 14)[0]
    if dib_size < 40 or 14 + dib_size > len(data):
        raise ValueError(f"{path}: unsupported BMP DIB header size {dib_size}")
    if pixel_offset < 14 + dib_size:
        raise ValueError(f"{path}: BMP pixel data at offset {pixel_offset} starts inside the {14 + dib_size}-byte header")
    width, raw_height, planes, bpp, compression = struct.unpack_from("<iiHHI", data, 18)
    if width <= 0 or raw_height == 0 or planes != 1:
        raise ValueError(f"{path}: invalid BMP dimensions ({width}x{raw_height}, planes={planes})")
    if compression != 0 or bpp not in (24, 32):
        raise ValueError(f"{path}: unsupported BMP format (bpp={bpp}, compression={compression})")
    height = abs(raw_height)
    top_down = raw_height < 0
    bytes_per_pixel = bpp // 8
    row_stride = ((width * bpp + 31) // 32) * 4
    if pixel_offset > len(data) or pixel_offset + row_stride * height > len(data):
        raise ValueError(f"{path}: truncated BMP pixel payload")
    out = bytearray(width * height * 3)
    for y in range(height):
        src_row = y if top_down else (height - 1 - y)
        src_base = pixel_offset + src_row * row_stride
        dst_base = y * width * 3
        for x in range(width):
            sp = src_base + x * bytes_per_pixel
            dp = dst_base + x * 3
            out[dp] = data[sp + 2]
            out[dp + 1] = data[sp + 1]
            out[dp + 2] = data[sp]
    return width, height, bytes(out)


def load_rgb_image(path):
    data = Path(path).read_bytes()
    if data[:2] == b"BM":
        return _load_bmp_rgb(data, path)
    if data[:2] == b"P6":
        return _load_ppm_p6(data, path)
    raise ValueError(f"{path}: unsupported image format (expected 24/32-bit BMP or binary P6 PPM)")


def compare_images_tiles(img_a, img_b, tile_size=16):
    if type(tile_size) is not int or tile_size <= 0:
        raise ValueError("tile_size must be a positive integer")
    width_a, height_a, bytes_a = img_a
    width_b, height_b, bytes_b = img_b
    if (width_a, height_a) != (width_b, height_b):
        raise ValueError(f"image dimensions differ: {(width_a, height_a)} vs {(width_b, height_b)}")
    if width_a <= 0 or height_a <= 0:
        raise ValueError("image dimensions must be positive")
    expected = width_a * height_a * 3
    if len(bytes_a) != expected or len(bytes_b) != expected:
        raise ValueError("RGB buffer length does not match image dimensions")
    sum_abs = 0
    sum_sq = 0
    max_abs = 0
    for a, b in zip(bytes_a, bytes_b):
        diff = a - b if a >= b else b - a
        sum_abs += diff
        sum_sq += diff * diff
        if diff > max_abs:
            max_abs = diff
    total_channels = expected
    mean_abs_diff = sum_abs / total_channels
    identical = max_abs == 0
    psnr_db = None if identical else 10.0 * math.log10((255.0 * 255.0) / (sum_sq / total_channels))
    tiles_x = math.ceil(width_a / tile_size)
    tiles_y = math.ceil(height_a / tile_size)
    max_tile_mean = -1.0
    worst_tile_xy = [0, 0]
    tile_means = []
    row_bytes = width_a * 3
    for ty in range(tiles_y):
        y0 = ty * tile_size
        y1 = min(height_a, y0 + tile_size)
        for tx in range(tiles_x):
            x0 = tx * tile_size
            x1 = min(width_a, x0 + tile_size)
            tile_sum = 0
            span_bytes = (x1 - x0) * 3
            for y in range(y0, y1):
                start = y * row_bytes + x0 * 3
                end = start + span_bytes
                for idx in range(start, end):
                    va = bytes_a[idx]
                    vb = bytes_b[idx]
                    tile_sum += va - vb if va >= vb else vb - va
            tile_mean = tile_sum / ((x1 - x0) * (y1 - y0) * 3)
            tile_means.append(tile_mean)
            if tile_mean > max_tile_mean:
                max_tile_mean = tile_mean
                worst_tile_xy = [tx, ty]
    return {
        "width": width_a,
        "height": height_a,
        "tile_size": tile_size,
        "tile_count": tiles_x * tiles_y,
        "tiles_x": tiles_x,
        "identical": identical,
        "mean_abs_diff": mean_abs_diff,
        "max_abs_diff": max_abs,
        "psnr_db": psnr_db,
        "max_tile_mean_abs_diff": max_tile_mean,
        "worst_tile_xy": worst_tile_xy,
        "tile_means": tile_means,
    }


def _resolve_image(image_or_path):
    if isinstance(image_or_path, (str, Path)):
        return load_rgb_image(image_or_path)
    return image_or_path


def evaluate_visual_triplet(baseline_a, baseline_a2, candidate_b, *, tile_size=16, noise_multiplier=2.0, min_floor_diff=1.0):
    img_a = _resolve_image(baseline_a)
    img_a2 = _resolve_image(baseline_a2)
    img_b = _resolve_image(candidate_b)
    aa2 = compare_images_tiles(img_a, img_a2, tile_size=tile_size)
    ab = compare_images_tiles(img_a, img_b, tile_size=tile_size)
    floor = float(min_floor_diff)
    tiles_x = aa2["tiles_x"]
    tile_passed = True
    worst_tile_threshold = floor
    worst_tile_diff = -1.0
    failed_tile_xy = None
    for index, (noise_mean, cand_mean) in enumerate(zip(aa2["tile_means"], ab["tile_means"])):
        limit = max(noise_mean * noise_multiplier, floor)
        if cand_mean > limit:
            tile_passed = False
            if cand_mean - limit > worst_tile_diff - worst_tile_threshold or failed_tile_xy is None:
                worst_tile_diff = cand_mean
                worst_tile_threshold = limit
                failed_tile_xy = [index % tiles_x, index // tiles_x]
        elif failed_tile_xy is None and cand_mean > worst_tile_diff:
            worst_tile_diff = cand_mean
            worst_tile_threshold = limit
    threshold_frame = max(aa2["mean_abs_diff"] * noise_multiplier, floor)
    passed = tile_passed and ab["mean_abs_diff"] <= threshold_frame
    aa2_summary = {key: value for key, value in aa2.items() if key != "tile_means"}
    ab_summary = {key: value for key, value in ab.items() if key != "tile_means"}
    return {
        "passed": passed,
        "tile_size": tile_size,
        "worst_tile_diff": worst_tile_diff,
        "threshold_tile_diff": worst_tile_threshold,
        "threshold_frame_diff": threshold_frame,
        "failed_tile_xy": failed_tile_xy,
        "baseline_noise": aa2_summary,
        "candidate_diff": ab_summary,
    }


def cell(value):
    if value is None:
        return "<em>not recorded</em>"
    text = json.dumps(value, ensure_ascii=False) if not isinstance(value, str) else value
    return text.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace("|", "&#124;").replace("\r", " ").replace("\n", " ")


def markdown(report):
    lines = ["# Performance comparison", "", "| Capture | Commit | Trace | Presents | Window (ms) |",
             "| --- | --- | --- | ---: | ---: |"]
    for label in ("baseline", "candidate"):
        summary = report[label]
        lines.append(f"| {label} | {cell(summary['commit'])} | {cell(summary['trace'])} | "
                     f"{summary['presents']} | {summary['window']['ms']:.3f} |")
    lines.extend(["", *[f"- {note}" for note in report["notes"]]])
    if report["configuration_differences"]:
        lines.extend(["", "## Configuration differences", "", "| Setting | Baseline | Candidate |", "| --- | --- | --- |"])
        for key, values in report["configuration_differences"].items():
            lines.append(f"| {cell(key)} | {cell(values['baseline'])} | {cell(values['candidate'])} |")
    for title, key, change in (("Frame and GPU times (ms)", "metrics_ms", "Change"),
                               ("Top phases (ms per frame)", "top_phases_ms_per_frame", "Change"),
                               ("Worker busy time (%)", "worker_busy_pct", "Change (pp)")):
        lines.extend(["", f"## {title}", "", f"| Metric | Baseline | Candidate | {change} | Change (%) |",
                      "| --- | ---: | ---: | ---: | ---: |"])
        for name, values in report[key].items():
            columns = ["n/a" if values[field] is None else format(values[field], "+.3f" if field.startswith("change") else ".3f")
                       for field in ("baseline", "candidate", "change", "change_pct")]
            lines.append(f"| {cell(name)} | {' | '.join(columns)} |")
    if any(values["baseline"] is not None or values["candidate"] is not None for values in report["graphics_track"].values()):
        lines.extend(["", "## Graphics track (per present)", "", "| Metric | Baseline | Candidate | Change | Change (%) |",
                      "| --- | ---: | ---: | ---: | ---: |"])
        for name, values in report["graphics_track"].items():
            columns = ["n/a" if values[field] is None else format(values[field], "+.3f" if field.startswith("change") else ".3f")
                       for field in ("baseline", "candidate", "change", "change_pct")]
            lines.append(f"| {cell(GRAPHICS_LABELS.get(name, name))} | {' | '.join(columns)} |")
    if "cpu_ms_per_present" in report:
        cpu = report["cpu_ms_per_present"]
        rows = [("process", cpu["process"]), *(("thread " + name, values) for name, values in cpu["threads"].items())]
        lines.extend(["", "## CPU time per present (ms)", "", "| Metric | Baseline | Candidate | Change | Change (%) |",
                      "| --- | ---: | ---: | ---: | ---: |"])
        for name, values in rows:
            columns = ["n/a" if values[field] is None else format(values[field], "+.3f" if field.startswith("change") else ".3f")
                       for field in ("baseline", "candidate", "change", "change_pct")]
            lines.append(f"| {cell(name)} | {' | '.join(columns)} |")
    if "frame_intervals" in report:
        lines.extend(["", "## Frame interval tails & hitches", "", "| Metric | Baseline | Candidate | Change | Change (%) |",
                      "| --- | ---: | ---: | ---: | ---: |"])
        for name, values in report["frame_intervals"]["deltas"].items():
            columns = ["n/a" if values[field] is None else format(values[field], "+.3f" if field.startswith("change") else ".3f")
                       for field in ("baseline", "candidate", "change", "change_pct")]
            lines.append(f"| {cell(name)} | {' | '.join(columns)} |")
    if "visual_triplet" in report:
        vt = report["visual_triplet"]
        status = "PASS" if vt["passed"] else "FAIL"
        failed_xy = vt.get("failed_tile_xy")
        tile_diff = vt.get("worst_tile_diff", vt["candidate_diff"]["max_tile_mean_abs_diff"])
        if failed_xy is not None:
            tile_clause = f"failed tile ({failed_xy[0]}, {failed_xy[1]}) diff `{tile_diff:.3f}` > `{vt['threshold_tile_diff']:.3f}`"
        else:
            tile_clause = f"max tile diff `{tile_diff:.3f}` <= `{vt['threshold_tile_diff']:.3f}`"
        mean_diff = vt["candidate_diff"]["mean_abs_diff"]
        mean_op = "<=" if mean_diff <= vt["threshold_frame_diff"] else ">"
        lines.extend(["", "## Visual triplet gate", "",
                      f"- Verdict: **{status}** (tile {vt['tile_size']}x{vt['tile_size']}, "
                      f"{tile_clause}, mean diff `{mean_diff:.3f}` {mean_op} `{vt['threshold_frame_diff']:.3f}`)"])
    return "\n".join(lines) + "\n"


def positive_line_number(value):
    line = int(value)
    if line < 1:
        raise argparse.ArgumentTypeError("line number must be a positive integer")
    return line


def add_summary_selectors(parser):
    for side in ("baseline", "candidate"):
        group = parser.add_mutually_exclusive_group()
        group.add_argument(f"--{side}-trace", help=f"exact trace field to select in the {side} JSONL")
        group.add_argument(f"--{side}-line", type=positive_line_number,
                           help=f"one-based file line in the {side} JSONL, counting blank lines")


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


def add_frame_interval_options(parser):
    parser.add_argument("--frame-intervals-base", type=Path, help="Optional raw frame-interval file for baseline tail & hitch summary")
    parser.add_argument("--frame-intervals-candidate", type=Path, help="Optional raw frame-interval file for candidate tail & hitch summary")
    parser.add_argument("--frame-output-handle", type=int, metavar="HANDLE",
                        help="Use only this video output in both frame timing logs for interval and hitch metrics. "
                             "Without this option all outputs contribute. Summary metrics are unchanged.")


def add_frame_intervals(report, args):
    handle = args.frame_output_handle
    if handle is not None:
        if args.frame_intervals_base is None:
            raise ValueError("--frame-output-handle requires both frame interval files")
        if not 0 <= handle <= 0xffffffff:
            raise ValueError("--frame-output-handle must be between 0 and 4294967295")
    if args.frame_intervals_base is not None:
        report["frame_intervals"] = compare_frame_intervals(
            load_frame_intervals(args.frame_intervals_base, output_handle=handle),
            load_frame_intervals(args.frame_intervals_candidate, output_handle=handle),
        )
        if handle is not None:
            report["notes"].append(f"Frame intervals selected for output handle {handle}.")


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="Compare two aps5-summary.jsonl captures with optional "
                                     "frame-interval tail summaries and an A/A2/B visual triplet gate (exits 1 on visual FAIL). "
                                     "Timing comparisons report numerical differences, not statistical significance.")
    parser.add_argument("baseline", type=Path, help="Baseline summary JSONL file")
    parser.add_argument("candidate", type=Path, help="Candidate summary JSONL file")
    parser.add_argument("--require-matching-context", action="store_true",
                        help="reject differences in recorded configuration, including optional machine/title metadata; scene identity is not checked")
    add_summary_selectors(parser)
    add_frame_interval_options(parser)
    parser.add_argument("--visual-triplet", nargs=3, type=Path, metavar=("BASE_A", "BASE_A2", "CANDIDATE_B"),
                        help="Optional A/A2/B 24/32-bit BMP or P6 PPM triplet for local-tile visual gate")
    parser.add_argument("--tile-size", type=positive_line_number, default=16, help="Local tile size in pixels for --visual-triplet (default: 16)")
    parser.add_argument("--json", action="store_true", help="Write JSON instead of Markdown")
    args = parser.parse_args(argv)
    try:
        if (args.frame_intervals_base is None) != (args.frame_intervals_candidate is None):
            raise ValueError("--frame-intervals-base and --frame-intervals-candidate must be passed together")
        baseline = load_summary(args.baseline, args.baseline_trace, summary_line=args.baseline_line)
        candidate = load_summary(args.candidate, args.candidate_trace, summary_line=args.candidate_line)
        report = compare(baseline, candidate)
        add_frame_intervals(report, args)
        if args.visual_triplet is not None:
            report["visual_triplet"] = evaluate_visual_triplet(*args.visual_triplet, tile_size=args.tile_size)
        if args.require_matching_context and report["configuration_differences"]:
            raise ValueError("recorded configuration differs: " + ", ".join(report["configuration_differences"]))
        if args.json:
            try:
                output = json.dumps(report, indent=2, ensure_ascii=False, allow_nan=False) + "\n"
            except RecursionError as error:
                raise ValueError(f"JSON report: {error}") from error
        else:
            output = markdown(report)
    except (OSError, ValueError, OverflowError, RecursionError) as error:
        parser.exit(2, f"{parser.prog}: {error}\n")
    write_stdout(output)
    if report.get("visual_triplet") and not report["visual_triplet"]["passed"]:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
