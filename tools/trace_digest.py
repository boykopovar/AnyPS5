import argparse
import bisect
import codecs
import collections
import decimal
import gzip
import heapq
import html
import json
import math
import os
import re
import sys
import zlib
from io import BufferedReader, StringIO, TextIOWrapper
from pathlib import Path

from performance_compare import CONTEXT, OPTIONAL_INTEGERS, OPTIONAL_STRINGS, unique_json_object

DESCRIPTION = """Digest of an APS5_TRACE_FRAMES / APS5_TRACE_SECONDS capture (aps5-trace-*.json.gz) for an issue or a
pull request: the summary line, the slowest frames with their largest slices, the busy and wait time of each
thread, the largest slices per frame, the longest waits, the largest GPU batches with the CPU slices that
recorded them (when the trace carries batch ids), the GPU time per command class of the batches that carry class ranges
(APS5_PROFILE_GPU or APS5_PROFILE_GPU_EVERY), per present they were recorded in, and, with --stacks, the hottest functions of an
APS5_SAMPLE_WORKER collapsed-stack file. The summary line is read from aps5-summary.jsonl next to the trace
unless --summary names another file.

Buffer-full markers report lost events even without a summary. Slice-based timings, waits and batch
inventories then describe retained events only; untraced time is not evidence of idle time.
The gpu thread's busy time is the union of its retained ranges within the frame window; the producer's summary
and the per-slice inventories retain accumulated durations and can count overlapping work separately.

A summary file written by APS5_TRACE_SUMMARY_EVERY (aps5-summary.jsonl, or any .jsonl) is digested as a table with
one row per interval and a text sparkline of the frame p99, of the GPU busy time per present and, when the lines
carry it, of the process CPU time per present; the lines of window captures in the same file are skipped."""

RAMP = "._:-=+*#%@"
MISSING = "?"
INTERVAL_IDENTITY_STRINGS = ("commit", *CONTEXT, *OPTIONAL_STRINGS)
INTERVAL_IDENTITY_KEYS = (*INTERVAL_IDENTITY_STRINGS, *OPTIONAL_INTEGERS, "dirty", "env")
ALLOCATION_POOLS = ("buffer_pool", "reference_storage", "staging_shadow", "host_import")
ALLOCATION_FIELDS = ("allocations", "allocated_bytes", "frees", "freed_bytes")
MIB = 1024 * 1024
COUNTER_MAX = 2 ** 64 - 1
TRANSFER_REASONS = ("buffer_upload", "input_mirror", "resident_mirror", "resident_mirror_readback", "staging_copy_in",
                    "staging_copy_back", "buffer_write_back", "storage_image_write_back", "detile_upload", "host_import_bound",
                    "draw_input", "draw_input_mirror", "color_target_upload", "color_target_write_back", "present_upload")


def allocation_maps(record, field):
    if field not in record:
        return None
    pools = record[field]
    if not isinstance(pools, dict) or any(not isinstance(name, str) or not isinstance(counts, dict) for name, counts in pools.items()):
        raise ValueError(f"{field} must map pool names to objects")
    return pools


def validate_device_allocations(record):
    pools = allocation_maps(record, "device_allocations")
    for name, counts in (pools or {}).items():
        if any(type(counts.get(field)) is not int or not 0 <= counts[field] <= COUNTER_MAX for field in ALLOCATION_FIELDS):
            raise ValueError(f"device_allocations.{name} must have {', '.join(ALLOCATION_FIELDS)} as integers from 0 to {COUNTER_MAX}")
    rates = allocation_maps(record, "device_allocations_per_present")
    for name, counts in (rates or {}).items():
        for field in ALLOCATION_FIELDS:
            if field not in counts:
                raise ValueError(f"device_allocations_per_present.{name} has no {field}")
            interval_number(counts[field], f"device_allocations_per_present.{name}.{field}")


def allocation_pools(records):
    present = [pools for pools in records if pools]
    return [name for name in ALLOCATION_POOLS if any(name in pools for pools in present)] + sorted({name for pools in present for name in pools if name not in ALLOCATION_POOLS})


def allocation_cell(counts):
    if counts is None:
        return "-"
    return f"{counts['allocations']} / {counts['frees']} ({counts['allocated_bytes'] / MIB:.1f} / {counts['freed_bytes'] / MIB:.1f} MiB)"


def allocation_text(record):
    validate_device_allocations(record)
    pools = record.get("device_allocations")
    if not pools:
        return None
    return "Allocations / frees: " + ", ".join(f"{markdown_text(name)} {allocation_cell(pools[name])}" for name in allocation_pools([pools]))


SUBMIT_CAUSES = ("label_deadline", "batch_cap", "gpu_idle", "guest_wait", "end_of_submission", "open_work", "label_read", "other")


def per_present_counts(record, field, required):
    counts = record.get(field)
    if counts is None:
        return None
    if not isinstance(counts, dict) or not set(required) <= set(counts):
        raise ValueError(f"{field} must be an object with {', '.join(required)}")
    for name, value in counts.items():
        interval_number(value, f"{field}.{name}")
    return counts


def submits_per_present(record):
    return per_present_counts(record, "submits_per_present", ("total",))


def gpu_write_waits_per_present(record):
    return per_present_counts(record, "gpu_write_waits_per_present", ("count", "ms"))


def submit_causes(rates):
    return [name for name in SUBMIT_CAUSES if any(rate and rate.get(name) for rate in rates)]


def submit_wait_text(record):
    rates = submits_per_present(record)
    waits = gpu_write_waits_per_present(record)
    parts = []
    if rates is not None:
        largest = sorted(((name, value) for name, value in rates.items() if name != "total" and value), key=metric_rank)
        detail = ", ".join(f"{markdown_text(name)} {value:.1f}" for name, value in largest)
        parts.append(f"submits {rates['total']:.1f} per present" + (f" ({detail})" if detail else ""))
    if waits is not None:
        parts.append(f"waits for GPU writes {waits['count']:.1f} per present, {waits['ms']:.2f} ms per present")
    return "; ".join(parts) or None


def validate_transfer_bytes(record):
    if "transfer_bytes" not in record:
        return
    transfers = record["transfer_bytes"]
    if not isinstance(transfers, dict) or any(not isinstance(name, str) or type(value) is not int or not 0 <= value <= COUNTER_MAX for name, value in transfers.items()):
        raise ValueError(f"transfer_bytes must map names to integers from 0 to {COUNTER_MAX}")
    unknown = sorted(set(transfers) - {*TRANSFER_REASONS, "total"})
    if unknown:
        raise ValueError(f"transfer_bytes has unknown reasons: {', '.join(map(repr, unknown))}")
    if "total" not in transfers:
        raise ValueError("transfer_bytes has no total")
    if transfers["total"] != sum(value for name, value in transfers.items() if name != "total"):
        raise ValueError("transfer_bytes total must equal the sum of its reasons")


def transfer_mib_per_present(record):
    validate_transfer_bytes(record)
    transfers = record.get("transfer_bytes")
    if transfers is None:
        return None
    presents = record.get("presents")
    if type(presents) is not int or presents < 0:
        raise ValueError("presents must be a non-negative integer")
    scale = 1.0 / (presents * MIB) if presents else 0.0
    result = {name: value * scale for name, value in transfers.items() if name != "total"}
    result["total"] = sum(value for name, value in transfers.items() if name != "total") * scale
    return result


def transfer_reasons(rates):
    return [name for name in TRANSFER_REASONS if any(rate and rate.get(name) for rate in rates)]


def transfer_text(record):
    rates = transfer_mib_per_present(record)
    if rates is None:
        return None
    largest = sorted(((name, value) for name, value in rates.items() if name != "total" and value), key=metric_rank)[:3]
    detail = ", ".join(f"{markdown_text(name)} {value:.2f}" for name, value in largest)
    return f"bytes moved {rates['total']:.2f} MiB per present" + (f" ({detail})" if detail else "")


def is_wait(name):
    return "wait" in name.lower()


def metric_rank(entry):
    name, value = entry
    return -value, name


CPU_FIELDS = ("process_cpu_ms_per_present", "thread_cpu_ms_per_present")


def validate_cpu(record):
    if "process_cpu_ms_per_present" in record:
        interval_number(record["process_cpu_ms_per_present"], "process_cpu_ms_per_present")
    threads = record.get("thread_cpu_ms_per_present", {})
    if not isinstance(threads, dict):
        raise ValueError("thread_cpu_ms_per_present must be an object")
    for name, value in threads.items():
        interval_number(value, f"thread_cpu_ms_per_present.{name}")


def thread_cpu_text(record):
    threads = record.get("thread_cpu_ms_per_present")
    if not threads:
        return None
    return "Thread CPU (ms per present): " + ", ".join(f"{markdown_text(name)} {value:.1f}" for name, value in sorted(threads.items(), key=metric_rank))


def _event_value(value, label, index):
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ValueError(f"trace event {index}: {label} must be a finite number")
    try:
        number = float(value)
    except (TypeError, ValueError, OverflowError):
        raise ValueError(f"trace event {index}: {label} must be a finite number") from None
    if not math.isfinite(number) or abs(number) >= 1e300:
        raise ValueError(f"trace event {index}: {label} must be a finite number")
    return number


def _event_number(event, key, index):
    return _event_value(event.get(key), key, index)


def _event_tid(event, index):
    tid = event.get("tid")
    if isinstance(tid, bool) or not isinstance(tid, int):
        raise ValueError(f"trace event {index}: tid must be an integer")
    return tid


def _event_args(event, index):
    args = event.get("args", {})
    if not isinstance(args, dict):
        raise ValueError(f"trace event {index}: args must be an object")
    return args


class Trace:
    def __init__(self, document, *, include_batches=True):
        self.threads = {}
        self.slices = collections.defaultdict(list)
        self.presents = []
        self.window_end = None
        self.folded = collections.defaultdict(list)
        self.batched = []
        self.batch_marks = []
        self.losses = []
        if not isinstance(document, (list, dict)):
            raise ValueError("trace must be an event array or object")
        if isinstance(document, dict) and document and "traceEvents" not in document:
            raise ValueError("trace object must contain a traceEvents array")
        events = document if isinstance(document, list) else document.get("traceEvents", [])
        if not isinstance(events, list):
            raise ValueError("traceEvents must be an array")
        for index, event in enumerate(events):
            if not isinstance(event, dict):
                raise ValueError(f"trace event {index} must be an object")
            phase = event.get("ph")
            if phase == "M" and event.get("name") == "thread_name":
                tid = _event_tid(event, index)
                name = _event_args(event, index).get("name")
                if not isinstance(name, str):
                    raise ValueError(f"trace event {index}: args.name must be a string")
                self.threads[tid] = name
            elif phase == "X":
                tid = _event_tid(event, index)
                name = event.get("name")
                if not isinstance(name, str):
                    raise ValueError(f"trace event {index}: name must be a string")
                ts = _event_number(event, "ts", index)
                dur = _event_number(event, "dur", index)
                if dur < 0:
                    raise ValueError(f"trace event {index}: dur must be non-negative")
                self.slices[tid].append([ts, dur, name, 0, False])
                args = _event_args(event, index)
                if "batch" in args:
                    batch = args["batch"]
                    if isinstance(batch, bool) or not isinstance(batch, (int, str)):
                        raise ValueError(f"trace event {index}: args.batch must be an integer or a string")
                    if include_batches:
                        self.batched.append((tid, ts, dur, name, batch))
            elif phase == "i" and event.get("name") == "present":
                args = _event_args(event, index)
                ts = _event_number(event, "ts", index)
                self.presents.append((ts, args.get("present")))
                if "first_batch" in args:
                    first = args["first_batch"]
                    if isinstance(first, bool) or not isinstance(first, int) or first < 1:
                        raise ValueError(f"trace event {index}: args.first_batch must be a positive integer")
                    self.batch_marks.append((ts, first))
            elif phase == "i" and event.get("name") == "trace buffer full":
                tid = _event_tid(event, index)
                ts = _event_number(event, "ts", index)
                lost = _event_args(event, index).get("events_lost")
                if isinstance(lost, bool) or not isinstance(lost, int) or lost < 0:
                    raise ValueError(f"trace event {index}: args.events_lost must be a nonnegative integer")
                if lost:
                    self.losses.append((tid, ts, lost))
            elif phase == "C":
                tid = _event_tid(event, index)
                self.folded[tid].append((_event_number(event, "ts", index),
                    sum(_event_value(value, "args value", index) for value in _event_args(event, index).values())))
            elif phase == "i" and event.get("name") == "present window end":
                self.window_end = _event_number(event, "ts", index)
        self.presents.sort(key=lambda present: present[0])
        for slices in self.slices.values():
            slices.sort(key=lambda entry: (entry[0], -entry[1]))
            stack = []
            for entry in slices:
                start = round(entry[0] * 1000)
                while stack and start >= round(stack[-1][0] * 1000) + round(stack[-1][1] * 1000):
                    stack.pop()
                entry[3] = len(stack)
                entry[4] = bool(stack and (stack[-1][4] or is_wait(stack[-1][2])))
                stack.append(entry)

    def select_threads(self, names):
        available = self.threads.keys() | self.slices.keys() | self.folded.keys() | {tid for tid, _, _ in self.losses}
        unknown = set(names) - {self.name(tid) for tid in available}
        if unknown:
            raise ValueError("unknown thread: " + ", ".join(sorted(unknown)))
        selected = {tid for tid in available if self.name(tid) in names}
        self.threads = {tid: name for tid, name in self.threads.items() if tid in selected}
        self.slices = {tid: slices for tid, slices in self.slices.items() if tid in selected}
        self.folded = {tid: value for tid, value in self.folded.items() if tid in selected}
        self.batched = [entry for entry in self.batched if entry[0] in selected]
        self.losses = [entry for entry in self.losses if entry[0] in selected]

    def name(self, tid):
        return self.threads.get(tid, f"tid {tid}")

    def frame_boundaries(self):
        bounds = [ts for ts, _ in self.presents]
        if self.window_end is not None:
            bounds.append(self.window_end)
        return bounds

    def summary_end(self, summary):
        if not summary:
            return None
        window = summary["window"]
        if not isinstance(window, dict):
            raise ValueError("window must be an object")
        ms = interval_number(window["ms"], "window.ms")
        if self.window_end is not None and round(self.window_end / 1000, 3) == ms:
            return self.window_end
        end = ms * 1000.0
        if not math.isfinite(end):
            raise ValueError("window.ms is too large to convert to microseconds")
        return end

    def frames(self, end):
        starts = [ts for ts, _ in self.presents]
        if end is None:
            end = self.window_end
        if end is None:
            end = starts[-1] if starts else 0.0
        bounds = [start for start in starts if start < end] + [end]
        return [(index, bounds[index], bounds[index + 1], self.presents[index][1]) for index in range(len(bounds) - 1)]


def load_trace(path, *, include_batches=True):
    compressed = str(path).lower().endswith(".gz")
    opener = gzip.open if compressed else open
    with opener(path, "rb") as source, TextIOWrapper(
        BufferedReader(source) if compressed else source, encoding="utf-8-sig"
    ) as handle:
        if handle.buffer.peek(2).startswith((codecs.BOM_UTF16_LE, codecs.BOM_UTF16_BE)):
            handle.reconfigure(encoding="utf-16")
        try:
            document = json.load(handle, object_pairs_hook=unique_json_object)
        except RecursionError as error:
            raise ValueError(f"{path}: trace JSON nesting is too deep: {error}") from error
        except ValueError as error:
            raise ValueError(f"{path}: {error}") from error
        try:
            return Trace(document, include_batches=include_batches)
        except ValueError as error:
            raise ValueError(f"{error} (input: {path})") from error


def resolve_summary_path(path):
    path = Path(path)
    try:
        resolved = Path(os.path.realpath(path))
    except OSError as error:
        raise ValueError(str(error)) from error
    if resolved.is_symlink():
        try:
            resolved.stat()
        except OSError as error:
            raise ValueError(f"{path}: summary file is a symbolic link loop: {error}") from error
        raise ValueError(f"{path}: summary file is a symbolic link loop")
    return resolved


def _iter_summary_records(path, label=None, max_bytes=None):
    display = label if label is not None else path
    try:
        with (Path(path).open("rb") if max_bytes is not None else Path(path).open(encoding="utf-8-sig")) as handle:
            remaining = max_bytes
            number = 0
            while True:
                raw = handle.readline(-1 if remaining is None else remaining + 1)
                if not raw:
                    break
                if remaining is not None:
                    remaining -= len(raw)
                    if remaining < 0:
                        raise ValueError(f"{display}: summary exceeds {max_bytes} bytes")
                line = raw if remaining is None else raw.decode("utf-8-sig" if number == 0 else "utf-8")
                for line in StringIO(line, newline=None) if "\r" in line else (line,):
                    number += 1
                    if not line.strip():
                        continue
                    try:
                        record = json.loads(line, object_pairs_hook=unique_json_object)
                    except json.JSONDecodeError as error:
                        raise ValueError(f"{display}:{number}: invalid JSON: {error.msg}") from error
                    except RecursionError as error:
                        raise ValueError(f"{display}:{number}: JSON nesting is too deep") from error
                    except ValueError as error:
                        raise ValueError(f"{display}:{number}: {error}") from error
                    if not isinstance(record, dict):
                        raise ValueError(f"{display}:{number}: summary record must be an object")
                    yield number, record
    except UnicodeDecodeError as error:
        raise ValueError(f"{display}: {error}") from error


def load_summary_lines(path, numbered=False, label=None, max_bytes=None):
    records = _iter_summary_records(path, label=label, max_bytes=max_bytes)
    return list(records) if numbered else [record for _, record in records]


def load_summary(path, trace_path):
    if path:
        candidate = resolve_summary_path(path)
    else:
        hint = Path(trace_path).with_name("aps5-summary.jsonl")
        if not hint.exists() and not hint.is_symlink():
            return None
        candidate = resolve_summary_path(hint)
    label = Path(path) if path else hint
    name = Path(trace_path).name
    alternate = name[:-3] if name.lower().endswith(".gz") else name + ".gz"
    exact = None
    alias = None
    for _, record in _iter_summary_records(candidate, label=label):
        trace = record.get("trace")
        if trace == name:
            exact = record
        elif trace == alternate:
            alias = record
    return exact if exact is not None else alias


def load_stacks(path):
    stacks = []
    for number, line in enumerate(Path(path).read_text(encoding="utf-8-sig").split("\n"), 1):
        if line.startswith("#") or not line.strip():
            continue
        frames, _, count = line.rpartition(" ")
        if not (count.isascii() and count.isdigit()):
            raise ValueError(f"{path}:{number}: sample count must be a positive integer")
        weight = int(count)
        if weight <= 0 or any(not frame.strip() for frame in frames.split(";")):
            raise ValueError(f"{path}:{number}: expected nonempty frames and a positive sample count")
        stacks.append((frames.split(";"), weight))
    return stacks


def persistent_peaks(values):
    parent = list(range(len(values)))
    active = [False] * len(values)

    def find(index):
        while parent[index] != index:
            parent[index] = parent[parent[index]]
            index = parent[index]
        return index

    peaks = []
    for index in sorted(range(len(values)), key=values.__getitem__, reverse=True):
        active[index] = True
        for neighbour in (index - 1, index + 1):
            if not 0 <= neighbour < len(values) or not active[neighbour]:
                continue
            first, second = find(index), find(neighbour)
            if first == second:
                continue
            high, low = first, second
            if values[second] > values[first] or (values[second] == values[first] and second < first):
                high, low = second, first
            peaks.append((low, values[low] - values[index]))
            parent[low] = high
    if values:
        top = find(0)
        peaks.append((top, values[top] - min(values)))
    return sorted((entry for entry in peaks if entry[1] > 0), key=lambda entry: (-entry[1], entry[0]))


def recorded_span(trace, tid, frames, full_at):
    if not trace.slices.get(tid):
        return {}
    kept = [frame for frame in frames if frame[2] <= full_at]
    if not kept:
        return {}
    start, until = frames[0][1], kept[-1][2]
    span_us = until - start
    if span_us <= 0:
        return {}
    gpu = trace.name(tid) == "gpu"
    traced = waited = 0.0
    covered_until = -math.inf
    leaders = collections.Counter()
    for ts, dur, name, depth, nested in trace.slices[tid]:
        begin, end = max(ts, start), min(ts + dur, until)
        if end <= begin:
            continue
        waiting = is_wait(name)
        if depth == 0 or gpu:
            contribution = max(end - max(begin, covered_until), 0.0) if gpu else end - begin
            covered_until = max(covered_until, end)
            traced += contribution
            if contribution > 0 and not waiting:
                leaders[name] += contribution
        if waiting and not nested:
            waited += end - begin
    count = len(kept)
    return {"frames_before_full": count, "recorded_ms": span_us / 1000.0,
            "busy_ms_per_frame": (traced - waited) / 1000.0 / count, "wait_ms_per_frame": waited / 1000.0 / count,
            "busy_pct": 100.0 * (traced - waited) / span_us,
            "top": [{"name": name, "ms_per_frame": us / 1000.0 / count} for name, us in leaders.most_common(2)]}


def slowest_frames(trace, frames, worst):
    limit = slice(worst).indices(len(frames))[1]
    ranked = heapq.nsmallest(limit, frames, key=lambda frame: frame[1] - frame[2])
    if not ranked:
        return []
    chronological = sorted(ranked)
    slices_by_frame = {index: collections.Counter() for index, _, _, _ in ranked}
    for tid, slices in trace.slices.items():
        thread = trace.name(tid)
        first = 0
        for ts, dur, name, _, _ in slices:
            while first < len(chronological) and chronological[first][2] <= ts:
                first += 1
            if first == len(chronological):
                break
            finish = ts + dur
            candidate = first
            while candidate < len(chronological):
                index, begin, end, _ = chronological[candidate]
                if begin >= finish:
                    break
                overlap = min(finish, end) - max(ts, begin)
                if overlap > 0:
                    slices_by_frame[index][(name, thread)] += overlap
                candidate += 1
    return [{"present": present, "ms": (end - begin) / 1000.0, "at_ms": begin / 1000.0,
             "slices": [{"name": name, "thread": thread, "ms": us / 1000.0}
                        for (name, thread), us in slices_by_frame[index].most_common(4)]}
            for index, begin, end, present in ranked]


def digest(trace, summary=None, stacks=None, worst=5, top=10):
    window_end = trace.summary_end(summary)
    if summary:
        validate_device_allocations(summary)
        submits_per_present(summary)
        gpu_write_waits_per_present(summary)
        validate_cpu(summary)
        validate_transfer_bytes(summary)
    frames = trace.frames(window_end)
    span_us = frames[-1][2] - frames[0][1] if frames else 0.0
    count = max(len(frames), 1)
    result = {"summary": summary, "frames": len(frames), "window_ms": span_us / 1000.0}
    if trace.losses or (summary and summary.get("trace_dropped")):
        result["trace_incomplete"] = True
        result["event_loss"] = [{"thread": trace.name(tid), "at_ms": ts / 1000.0, "events_lost": lost, **recorded_span(trace, tid, frames, ts)}
                                for tid, ts, lost in trace.losses]

    result["slowest_frames"] = slowest_frames(trace, frames, worst)

    durations = [(end - begin) / 1000.0 for _, begin, end, _ in frames]
    result["persistent_spikes"] = [{"present": frames[index][3], "ms": durations[index], "at_ms": frames[index][1] / 1000.0, "persistence_ms": persistence}
                                   for index, persistence in persistent_peaks(durations)[:top]]

    threads = []
    totals = collections.Counter()
    waits = []
    for tid in sorted(trace.slices.keys() | trace.folded.keys()):
        slices = trace.slices.get(tid, [])
        traced = 0.0
        waited = 0.0
        leaders = collections.Counter()
        gpu = trace.name(tid) == "gpu"
        covered_until = -math.inf
        for ts, dur, name, depth, nested in slices:
            waiting = is_wait(name)
            begin = max(ts, frames[0][1]) if frames else ts
            end = min(ts + dur, frames[-1][2]) if frames else ts + dur
            overlap = max(end - begin, 0.0)
            if overlap > 0:
                totals[name] += overlap
                if depth == 0 or gpu:
                    contribution = max(end - max(begin, covered_until), 0.0) if gpu else overlap
                    covered_until = max(covered_until, end)
                    traced += contribution
                    if contribution > 0 and not waiting:
                        leaders[name] += contribution
                if waiting and not nested:
                    waited += overlap
            if waiting and not nested and (overlap > 0 or not frames):
                waits.append((overlap, name, trace.name(tid), max(ts, frames[0][1]) if frames else ts))
        threads.append({"thread": trace.name(tid), "busy_ms_per_frame": (traced - waited) / 1000.0 / count,
                        "wait_ms_per_frame": waited / 1000.0 / count,
                        "untraced_ms_per_frame": max(span_us - traced, 0.0) / 1000.0 / count,
                        "folded_ms_per_frame": sum(value for ts, value in trace.folded.get(tid, [])
                                                   if not frames or frames[0][1] <= ts < frames[-1][2]) / count,
                        "busy_pct": 100.0 * (traced - waited) / span_us if span_us else 0.0,
                        "wait_pct": 100.0 * waited / span_us if span_us else 0.0,
                        "top": [{"name": name, "ms_per_frame": us / 1000.0 / count} for name, us in leaders.most_common(2)]})
    result["threads"] = threads
    result["top_slices_ms_per_frame"] = [{"name": name, "ms": us / 1000.0 / count} for name, us in totals.most_common(top)]
    starts = [ts for ts, _ in trace.presents]
    longest = sorted(waits, reverse=True) if top is None else heapq.nlargest(top, waits)
    result["longest_waits"] = [{"name": name, "thread": thread, "ms": dur / 1000.0, "at_ms": ts / 1000.0,
                                "present": trace.presents[bisect.bisect_right(starts, ts) - 1][1] if starts and ts >= starts[0] else None}
                               for dur, name, thread, ts in longest]

    gpu = {tid for tid, name in trace.threads.items() if name == "gpu"}
    batches = [entry for entry in trace.batched if entry[0] in gpu and entry[3] == "batch"]
    if batches:
        ranges = collections.defaultdict(collections.Counter)
        recorded = collections.defaultdict(collections.Counter)
        for tid, ts, dur, name, batch in trace.batched:
            if tid in gpu:
                if name != "batch":
                    ranges[batch][name] += dur
            else:
                recorded[batch][(name, trace.name(tid))] += dur
        result["largest_gpu_batches"] = [{"batch": batch, "ms": dur / 1000.0, "at_ms": ts / 1000.0,
                                          "present": trace.presents[bisect.bisect_right(starts, ts) - 1][1] if starts and ts >= starts[0] else None,
                                          "gpu_ranges": [{"name": name, "ms": us / 1000.0} for name, us in ranges[batch].most_common(3)],
                                          "recorded_by": [{"name": name, "thread": thread, "ms": us / 1000.0} for (name, thread), us in recorded[batch].most_common(4)]}
                                         for _, ts, dur, _, batch in sorted(batches, key=lambda entry: -entry[2])[:worst]]
        spans = [(batch, dur) for _, ts, dur, _, batch in batches if not frames or frames[0][1] <= ts < frames[-1][2]]
        in_window = {batch for batch, _ in spans}
        timed = set()
        classes = collections.defaultdict(lambda: [0, 0.0])
        for tid, ts, dur, name, batch in trace.batched:
            if tid in gpu and batch in in_window and name != "batch" and not name.startswith("program "):
                timed.add(batch)
                classes[name][0] += 1
                classes[name][1] += dur
        if timed:
            timed_us = [dur for batch, dur in spans if batch in timed]
            untimed_us = [dur for batch, dur in spans if batch not in timed]
            marks = sorted(first for ts, first in trace.batch_marks if frames and ts < frames[-1][2])
            estimated = len(marks) != count or not all(isinstance(batch, int) for batch in timed)
            presents = count * len(timed_us) / len(spans) if estimated else len({bisect.bisect_right(marks, batch) for batch in timed})
            mean = lambda values: sum(values) / len(values) / 1000.0 if values else None
            result["gpu_classes"] = {"timed_batches": len(timed_us), "untimed_batches": len(untimed_us),
                                     "timed_batch_ms": mean(timed_us), "untimed_batch_ms": mean(untimed_us), "timed_presents": presents, "timed_presents_estimated": estimated,
                                     "classes": [{"name": name, "ranges": number, "ms": us / 1000.0, "ms_per_timed_present": us / 1000.0 / presents}
                                                 for name, (number, us) in sorted(classes.items(), key=lambda entry: -entry[1][1])]}

    if stacks is not None:
        samples = sum(count for _, count in stacks)
        own = collections.Counter()
        inclusive = collections.Counter()
        truncated = 0
        common = None
        for frames_of, number in stacks:
            if frames_of[0] == "[truncated]":
                truncated += number
                frames_of = frames_of[1:]
            elif frames_of:
                common = set(frames_of) if common is None else common & set(frames_of)
            if not frames_of:
                continue
            own[frames_of[-1]] += number
            for frame in set(frames_of):
                inclusive[frame] += number
        common = common or set()
        for frame in common:
            del inclusive[frame]
        share = lambda value: 100.0 * value / samples if samples else 0.0
        result["stacks"] = {"samples": samples, "truncated_pct": share(truncated), "common_frames": len(common),
                            "self": [{"frame": frame, "pct": share(value)} for frame, value in heapq.nsmallest(top, own.items(), key=metric_rank)],
                            "total": [{"frame": frame, "pct": share(value)} for frame, value in heapq.nsmallest(top, inclusive.items(), key=metric_rank)]}
    return result


def markdown_text(value):
    escaped = html.escape(str(value))
    marker = re.match(r"^([ ]{0,3})(#{1,6}|[-+*]|[0-9]{1,9}[.)])(?=[ \t])", escaped)
    if marker:
        index = len(marker.group(1))
        escaped = escaped[:index] + f"&#{ord(escaped[index])};" + escaped[index + 1:]
    escaped = "".join("&#95;" if char == "_" and (index == 0 or index == len(escaped) - 1 or
                      not escaped[index - 1].isalnum() or not escaped[index + 1].isalnum()) else char
                      for index, char in enumerate(escaped))
    escaped = escaped.translate({ord(char): f"&#{ord(char)};" for char in "\\`*[]~@|"})
    return escaped.replace("\r\n", "\n").replace("\r", "\n").replace("\n", "<br>")


def table_cell(value):
    return markdown_text(value)


def markdown(result):
    lines = []
    if result.get("thread_filter"):
        lines += ["Thread filter: " + ", ".join(table_cell(name) for name in result["thread_filter"])
                  + ". Frame bounds, summary and stack samples remain capture-wide.", ""]
    summary = result["summary"]
    if summary:
        frame = summary["frame_ms"]
        threads_cpu = thread_cpu_text(summary)
        lines.append(f"**{markdown_text(summary['window']['spec'])}** from present {summary['window']['first_present']}: {summary['presents']} presents, "
                     f"frame p50 {frame['p50']:.1f} / p90 {frame['p90']:.1f} / p99 {frame['p99']:.1f} / max {frame['max']:.1f} ms, "
                     f"GPU busy {summary['gpu_busy_ms_per_present']:.1f} ms per present"
                     + (f", process CPU {summary['process_cpu_ms_per_present']:.1f} ms per present" if "process_cpu_ms_per_present" in summary else ""))
        if threads_cpu:
            lines.append(threads_cpu)
        churn = allocation_text(summary)
        if churn:
            lines.append(churn)
        submitted = submit_wait_text(summary)
        if submitted:
            lines.append(submitted[0].upper() + submitted[1:])
        moved = transfer_text(summary)
        if moved:
            lines.append(moved[0].upper() + moved[1:])
        lines.append(f"{markdown_text(summary['gpu'])}, {markdown_text(summary['driver'])}, {markdown_text(summary['os'])}, {markdown_text(summary['resolution'])}, commit {markdown_text(summary['commit'])}"
                     f"{' (dirty)' if summary.get('dirty') else ''}, dropped: {'yes' if summary['trace_dropped'] else 'no'}")
        lines.append("")
        lines.append("```json")
        lines.append(json.dumps(summary, separators=(",", ":")))
        lines.append("```")
    else:
        lines.append(f"{result['frames']} frames over {result['window_ms']:.1f} ms (no summary line found)")
    if result.get("trace_incomplete"):
        lines += ["", "**Incomplete trace:** recorded data was lost. Slice-based timings, waits and batch inventories cover retained events only; missing slices are not idle time. Summary statistics are reported separately."]
        for loss in result["event_loss"]:
            span = ""
            if "frames_before_full" in loss:
                largest = ", ".join(f"{markdown_text(entry['name'])} {entry['ms_per_frame']:.1f}" for entry in loss["top"])
                span = (f"; over the {loss['frames_before_full']} of {result['frames']} frames that ended before it: busy {loss['busy_ms_per_frame']:.1f} ms per frame "
                        f"({loss['busy_pct']:.0f} %), wait {loss['wait_ms_per_frame']:.1f}" + (f", largest {largest}" if largest else "")
                        + " (the thread table divides the retained slices by every frame)")
            lines.append(f"- {table_cell(loss['thread'])}: {loss['events_lost']} events lost; buffer full at {loss['at_ms']:.1f} ms{span}")
    lines.append("")
    lines.append("**Slowest frames** (largest slices inside each, inclusive)")
    lines.append("")
    for frame in result["slowest_frames"]:
        parts = ", ".join(f"{markdown_text(entry['name'])} ({markdown_text(entry['thread'])}) {entry['ms']:.1f}" for entry in frame["slices"])
        lines.append(f"- present {markdown_text(frame['present'])}: {frame['ms']:.1f} ms at {frame['at_ms']:.0f} ms: {parts}")
    lines.append("")
    lines.append("**Persistent spikes** (frame time above the fastest frame that separates it from a longer frame; one entry per stall, not per frame)")
    lines.append("")
    for spike in result["persistent_spikes"]:
        lines.append(f"- present {markdown_text(spike['present'])}: {spike['ms']:.1f} ms at {spike['at_ms']:.0f} ms, persistence {spike['persistence_ms']:.1f} ms")
    lines.append("")
    lines.append("**Threads** (ms per frame)")
    lines.append("")
    lines.append("| thread | busy | wait | untraced | in slices < 20 us | largest |")
    lines.append("|---|---|---|---|---|---|")
    for thread in result["threads"]:
        largest = ", ".join(f"{entry['name']} {entry['ms_per_frame']:.1f}" for entry in thread["top"])
        lines.append(f"| {table_cell(thread['thread'])} | {thread['busy_ms_per_frame']:.1f} ({thread['busy_pct']:.0f} %) | {thread['wait_ms_per_frame']:.1f} ({thread['wait_pct']:.0f} %) "
                     f"| {thread['untraced_ms_per_frame']:.1f} | {thread['folded_ms_per_frame']:.1f} | {table_cell(largest)} |")
    lines.append("")
    lines.append("**Largest slices** (ms per frame, inclusive, all threads): " + ", ".join(f"{markdown_text(entry['name'])} {entry['ms']:.1f}" for entry in result["top_slices_ms_per_frame"]))
    lines.append("")
    lines.append("**Longest waits**")
    lines.append("")
    for wait in result["longest_waits"]:
        lines.append(f"- {markdown_text(wait['name'])} ({markdown_text(wait['thread'])}) {wait['ms']:.1f} ms at {wait['at_ms']:.0f} ms, present {markdown_text(wait['present'])}")
    if "largest_gpu_batches" in result:
        lines.append("")
        lines.append("**Largest GPU batches** (GPU ranges inside, and the CPU slices that recorded each, inclusive)")
        lines.append("")
        for batch in result["largest_gpu_batches"]:
            ranges = ", ".join(f"{markdown_text(entry['name'])} {entry['ms']:.1f}" for entry in batch["gpu_ranges"]) or "no ranges"
            recorded = ", ".join(f"{markdown_text(entry['name'])} ({markdown_text(entry['thread'])}) {entry['ms']:.1f}" for entry in batch["recorded_by"]) or "no CPU slices"
            lines.append(f"- batch {markdown_text(batch['batch'])}: {batch['ms']:.1f} ms at {batch['at_ms']:.0f} ms, present {markdown_text(batch['present'])}: GPU {ranges}; recorded by {recorded}")
    if "gpu_classes" in result:
        classes = result["gpu_classes"]
        mean = lambda value: f"{value:.2f} ms" if value is not None else "none"
        lines.append("")
        basis = (f"about {classes['timed_presents']:.1f} presents' worth of batches, estimated from the share of batches with class ranges"
                 if classes["timed_presents_estimated"] else f"the {classes['timed_presents']} presents whose batches hold class ranges")
        lines.append(f"**GPU time by class** (ms per present over {basis}: class ranges in {classes['timed_batches']} of "
                     f"{classes['timed_batches'] + classes['untimed_batches']} batches; mean batch {mean(classes['timed_batch_ms'])} with class ranges, {mean(classes['untimed_batch_ms'])} without)")
        lines.append("")
        lines.append("- " + ", ".join(f"{markdown_text(entry['name'])} x{entry['ranges']} {entry['ms_per_timed_present']:.2f}" for entry in classes["classes"]))
    if "stacks" in result:
        stacks = result["stacks"]
        lines.append("")
        lines.append(f"**Worker stacks** ({stacks['samples']} samples, {stacks['truncated_pct']:.1f} % truncated; total leaves out the {stacks['common_frames']} frames every complete stack shares)")
        lines.append("")
        lines.append("- self: " + ", ".join(f"{markdown_text(entry['frame'])} {entry['pct']:.1f} %" for entry in stacks["self"]))
        lines.append("- total: " + ", ".join(f"{markdown_text(entry['frame'])} {entry['pct']:.1f} %" for entry in stacks["total"]))
    return "\n".join(lines) + "\n"


def load_intervals(path):
    path = Path(path)
    candidate = resolve_summary_path(path)
    lines = []
    for number, record in load_summary_lines(candidate, numbered=True, label=path):
        if "interval_start_s" not in record and "interval_end_s" not in record:
            continue
        try:
            validate_interval(record)
        except ValueError as error:
            raise ValueError(f"{path}:{number}: {error}") from error
        lines.append(record)
    return lines


def interval_number(value, field):
    try:
        valid = type(value) in (int, float) and math.isfinite(value) and value >= 0
    except OverflowError:
        valid = False
    if not valid:
        raise ValueError(f"{field} must be a finite non-negative number")
    return value


def validate_interval(record):
    start = interval_number(record.get("interval_start_s"), "interval_start_s")
    end = interval_number(record.get("interval_end_s"), "interval_end_s")
    if end < start:
        raise ValueError("interval_end_s must not precede interval_start_s")
    if type(record.get("presents")) is not int or record["presents"] < 0:
        raise ValueError("presents must be a non-negative integer")
    frames = record.get("frame_ms")
    if not isinstance(frames, dict):
        raise ValueError("frame_ms must be an object")
    values = [interval_number(frames.get(field), f"frame_ms.{field}") for field in ("p50", "p90", "p99", "max")]
    if values != sorted(values):
        raise ValueError("frame_ms must satisfy p50 <= p90 <= p99 <= max")
    interval_number(record.get("gpu_busy_ms_per_present"), "gpu_busy_ms_per_present")
    for field in ("worker_busy_pct", "top_phases_ms_per_frame"):
        values = record.get(field, {})
        if not isinstance(values, dict):
            raise ValueError(f"{field} must be an object")
        for name, value in values.items():
            interval_number(value, f"{field}.{name}")
    for field in ("owned_draw_counts", "owned_storage_counts"):
        counts = record.get(field, {})
        if not isinstance(counts, dict) or any(not isinstance(name, str) or type(value) is not int or value < 0 for name, value in counts.items()):
            raise ValueError(f"{field} must map names to non-negative integers")
    encoder = record.get("encoder", {})
    if not isinstance(encoder, dict):
        raise ValueError("encoder must be an object")
    for name in ("posts", "commands", "waits"):
        if name in encoder and (type(encoder[name]) is not int or encoder[name] < 0):
            raise ValueError(f"encoder.{name} must be a non-negative integer")
    if "wait_ms_per_frame" in encoder:
        interval_number(encoder["wait_ms_per_frame"], "encoder.wait_ms_per_frame")
    graphics = record.get("graphics_track", {})
    if not isinstance(graphics, dict) or any(not isinstance(name, str) or type(value) is not int or value < 0 for name, value in graphics.items()):
        raise ValueError("graphics_track must map names to non-negative integers")
    validate_device_allocations(record)
    submits_per_present(record)
    gpu_write_waits_per_present(record)
    validate_cpu(record)
    validate_transfer_bytes(record)
    if "trace_dropped" in record and type(record["trace_dropped"]) is not bool:
        raise ValueError("trace_dropped must be a boolean")
    for field in INTERVAL_IDENTITY_STRINGS:
        if field in record and not isinstance(record[field], str):
            raise ValueError(f"{field} must be a string")
    for field in OPTIONAL_INTEGERS:
        if field in record and (type(record[field]) is not int or record[field] < 0):
            raise ValueError(f"{field} must be a non-negative integer")
    if record.get("dirty") is not None and type(record["dirty"]) is not bool:
        raise ValueError("dirty must be a boolean or null")
    env = record.get("env", {})
    if not isinstance(env, dict) or any(not isinstance(value, str) for value in env.values()):
        raise ValueError("env must map names to strings")


def sparkline(values):
    high = max((value for value in values if value is not None), default=0.0)
    if high <= 0:
        return "".join(MISSING if value is None else RAMP[0] for value in values)
    return "".join(MISSING if value is None else RAMP[min(len(RAMP) - 1, int(value / high * (len(RAMP) - 1) + 0.5))] for value in values)


def digest_intervals(lines):
    rows = []
    for line in lines:
        workers = line.get("worker_busy_pct", {})
        busiest = min(workers.items(), key=metric_rank, default=None)
        phases = line.get("top_phases_ms_per_frame", {})
        largest = min(phases.items(), key=metric_rank, default=None)
        row = {"start_s": line["interval_start_s"], "end_s": line["interval_end_s"], "presents": line["presents"],
               "frame_ms": line["frame_ms"], "gpu_busy_ms_per_present": line["gpu_busy_ms_per_present"],
               "busiest_worker": {"thread": busiest[0], "pct": busiest[1]} if busiest else None,
               "top_phase": {"name": largest[0], "ms_per_frame": largest[1]} if largest else None,
               "trace_dropped": line.get("trace_dropped", False), "owned_draw_counts": line.get("owned_draw_counts"),
               "owned_storage_counts": line.get("owned_storage_counts"), "encoder": line.get("encoder"),
               "graphics_track": line.get("graphics_track"), "device_allocations": line.get("device_allocations"),
               "device_allocations_per_present": line.get("device_allocations_per_present"), "submits": line.get("submits"),
               "submits_per_present": submits_per_present(line), "gpu_write_waits": line.get("gpu_write_waits"),
               "gpu_write_waits_per_present": gpu_write_waits_per_present(line),
               "transfer_bytes": line.get("transfer_bytes"),
               "transfer_mib_per_present": transfer_mib_per_present(line)}
        row.update({field: line[field] for field in CPU_FIELDS if field in line})
        rows.append(row)
    first = lines[0] if lines else {}
    keys = INTERVAL_IDENTITY_KEYS
    changed = [index for index in range(1, len(lines)) if any(lines[index].get(key) != lines[index - 1].get(key) for key in keys)]
    return {"intervals": rows, "identity": {key: first.get(key) for key in keys}, "identity_changed_at": changed}


def markdown_intervals(result):
    rows = result["intervals"]
    identity = result["identity"]
    if not rows:
        return "no interval lines (interval_start_s) found\n"
    lines = [f"**{len(rows)} intervals**, {rows[0]['start_s']:.3f} to {rows[-1]['end_s']:.3f} s, {sum(row['presents'] for row in rows)} presents",
             f"{markdown_text(identity['gpu'])}, {markdown_text(identity['driver'])}, {markdown_text(identity['os'])}, {markdown_text(identity['resolution'])}, commit {markdown_text(identity['commit'])}"
             f"{' (dirty)' if identity.get('dirty') else ''}"]
    if result["identity_changed_at"]:
        lines.append("build, environment, host, resolution or title metadata changed at interval " + ", ".join(str(index + 1) for index in result["identity_changed_at"]))
    cpu = any("process_cpu_ms_per_present" in row for row in rows)
    lines += ["", f"| # | seconds | presents | p50 | p90 | p99 | max | GPU busy |{' CPU |' if cpu else ''} busiest worker | largest phase |",
              "|---|---|---|---|---|---|---|---|" + ("---|" if cpu else "") + "---|---|"]
    for index, row in enumerate(rows, 1):
        frame = row["frame_ms"]
        worker = f"{row['busiest_worker']['pct']:.0f} %" if row["busiest_worker"] else "-"
        phase = f"{row['top_phase']['name']} {row['top_phase']['ms_per_frame']:.1f}" if row["top_phase"] else "-"
        process = "" if not cpu else " - |" if "process_cpu_ms_per_present" not in row else f" {row['process_cpu_ms_per_present']:.1f} |"
        lines.append(f"| {index} | {row['start_s']:.3f}-{row['end_s']:.3f}{' (dropped)' if row['trace_dropped'] else ''} | {row['presents']} | {frame['p50']:.1f} | {frame['p90']:.1f} "
                     f"| {frame['p99']:.1f} | {frame['max']:.1f} | {row['gpu_busy_ms_per_present']:.1f} |{process} {worker} | {table_cell(phase)} |")
    cpu_names = sorted({name for row in rows for name in row.get("thread_cpu_ms_per_present", {})})
    if cpu_names:
        lines += ["", "**Thread CPU** (ms per present)", "", "| # | " + " | ".join(table_cell(name) for name in cpu_names) + " |", "|---|" + "---|" * len(cpu_names)]
        for index, row in enumerate(rows, 1):
            threads = row.get("thread_cpu_ms_per_present")
            lines.append(f"| {index} | " + " | ".join("-" if threads is None or name not in threads else f"{threads[name]:.1f}" for name in cpu_names) + " |")
    for field in ("owned_draw_counts", "owned_storage_counts"):
        count_names = sorted({name for row in rows for name in (row[field] or {})})
        if count_names:
            lines += ["", "| # | " + " | ".join(table_cell(name) for name in count_names) + " |", "|---|" + "---|" * len(count_names)]
            for index, row in enumerate(rows, 1):
                lines.append(f"| {index} | " + " | ".join(str(row[field].get(name, 0)) if row[field] is not None else "-" for name in count_names) + " |")
    if any(row["encoder"] and any(row["encoder"].get(name) for name in ("posts", "commands", "waits", "wait_ms_per_frame")) for row in rows):
        lines += ["", "| # | encoder posts | commands | waits | wait ms/frame |", "|---|---|---|---|---|"]
        for index, row in enumerate(rows, 1):
            encoder = row["encoder"]
            if encoder is None:
                lines.append(f"| {index} | - | - | - | - |")
                continue
            lines.append(f"| {index} | {encoder.get('posts', 0)} | {encoder.get('commands', 0)} | {encoder.get('waits', 0)} | {encoder.get('wait_ms_per_frame', 0.0):.2f} |")
    track = [row["graphics_track"] or {} for row in rows]
    if any(track):
        lines += ["", "| # | passes | continued | closed | top close reason | barriers | merged | copies | copy MiB |",
                  "|---|---|---|---|---|---|---|---|---|"]
        for index, (row, counts) in enumerate(zip(rows, track), 1):
            if row["graphics_track"] is None:
                lines.append(f"| {index} | " + " | ".join(["-"] * 8) + " |")
                continue
            closes = {name[len("Graphics.RenderPass.Close."):]: value for name, value in counts.items() if name.startswith("Graphics.RenderPass.Close.")}
            top_close, _ = min(closes.items(), key=metric_rank, default=("-", 0))
            barriers = sum(value for name, value in counts.items() if name.startswith("Graphics.Barrier."))
            merged = sum(value for name, value in counts.items() if name.startswith("Graphics.BarrierMerged."))
            lines.append(f"| {index} | {counts.get('Graphics.RenderPass', 0)} | {counts.get('Graphics.RenderPass.Continued', 0)} "
                         f"| {sum(closes.values())} | {table_cell(top_close)} | {barriers} | {merged} "
                         f"| {counts.get('Graphics.Copy', 0)} | {counts.get('Graphics.Copy.bytes', 0) / (1024 * 1024):.1f} |")
    pools = allocation_pools([row["device_allocations"] for row in rows])
    if pools:
        lines += ["", "Allocations / frees per interval (MiB allocated / freed)", "",
                  "| # | " + " | ".join(table_cell(name) for name in pools) + " |", "|---|" + "---|" * len(pools)]
        for index, row in enumerate(rows, 1):
            allocations = row["device_allocations"]
            lines.append(f"| {index} | " + " | ".join(allocation_cell(allocations.get(name) if allocations is not None else None) for name in pools) + " |")
    rates = [row["submits_per_present"] for row in rows]
    waits = [row["gpu_write_waits_per_present"] for row in rows]
    if any(rate is not None for rate in rates) or any(wait is not None for wait in waits):
        names = submit_causes(rates)
        lines += ["", "| " + " | ".join(["#", "submits per present", *(table_cell(name) for name in names), "GPU-write waits per present", "GPU-write wait ms per present"]) + " |",
                  "|---|---|" + "---|" * len(names) + "---|---|"]
        for index, (rate, wait) in enumerate(zip(rates, waits), 1):
            cells = ["-"] * (len(names) + 1) if rate is None else [f"{rate['total']:.1f}", *(f"{rate.get(name, 0.0):.1f}" for name in names)]
            cells += ["-", "-"] if wait is None else [f"{wait['count']:.1f}", f"{wait['ms']:.2f}"]
            lines.append("| " + " | ".join([str(index), *cells]) + " |")
    rates = [row["transfer_mib_per_present"] for row in rows]
    if any(rate is not None for rate in rates):
        names = transfer_reasons(rates)
        lines += ["", "| " + " | ".join(["#", "moved MiB per present", *(table_cell(name) for name in names)]) + " |",
                  "|---|---|" + "---|" * len(names)]
        for index, rate in enumerate(rates, 1):
            cells = ["-"] * (len(names) + 1) if rate is None else [f"{rate['total']:.2f}", *(f"{rate.get(name, 0.0):.2f}" for name in names)]
            lines.append("| " + " | ".join([str(index), *cells]) + " |")
    p99 = [row["frame_ms"]["p99"] for row in rows]
    gpu = [row["gpu_busy_ms_per_present"] for row in rows]
    lines += ["", "```", f"p99 ms  {sparkline(p99)}  0-{max(p99):.1f}", f"gpu ms  {sparkline(gpu)}  0-{max(gpu):.1f}"]
    if cpu:
        process = [row.get("process_cpu_ms_per_present") for row in rows]
        lines.append(f"cpu ms  {sparkline(process)}  0-{max(value for value in process if value is not None):.1f}")
    lines.append("```")
    return "\n".join(lines) + "\n"


def positive_budget(value):
    budget = float(value)
    if not math.isfinite(budget) or not 0 < budget < 1e300:
        raise argparse.ArgumentTypeError("frame budget must be positive and finite below 1e300")
    return budget


def frame_duration_ms(start, end):
    return float((decimal.Decimal(str(end)) - decimal.Decimal(str(start))) / 1000)


def hitch_runs(frames, budget, top):
    runs = []
    slow = 0
    total_excess = 0
    current = None
    for _, begin, end, present in frames:
        duration = frame_duration_ms(begin, end)
        if duration <= budget:
            current = None
            continue
        slow += 1
        if current is None:
            current = {"first": present, "at_ms": begin / 1000, "frames": 0, "excess_ms": 0, "peak_ms": 0}
            runs.append(current)
        current["last"] = present
        current["frames"] += 1
        current["peak_ms"] = max(current["peak_ms"], duration)
        excess = duration - budget
        current["excess_ms"] += excess
        total_excess += excess
    return {"over_budget": slow, "runs": len(runs), "total_excess_ms": total_excess,
            "hitches": heapq.nlargest(top, runs, key=lambda run: run["excess_ms"])}


def exclusive_segments(tid, slices, begin, end):
    active = {}
    finishes = []
    waiting = 0
    source = iter(enumerate(slices))
    upcoming = next(source, None)
    while finishes or upcoming:
        start = upcoming[1][0] if upcoming else math.inf
        now = min(start, finishes[0][0] if finishes else math.inf)
        if now >= end:
            break
        while finishes and finishes[0][0] <= now:
            _, index = heapq.heappop(finishes)
            waiting -= is_wait(active.pop(index))
        while upcoming and upcoming[1][0] == now:
            index, (_, duration, name, _, _) = upcoming
            finish = now + duration
            if finish > max(now, begin):
                active[index] = name
                waiting += is_wait(name)
                heapq.heappush(finishes, (finish, index))
            upcoming = next(source, None)
        if now >= begin or active:
            name = active[next(reversed(active))] if active else None
            yield max(begin, now), tid, name, bool(waiting)
    if active:
        yield end, tid, None, False


def phase_deltas(trace, costs, counts, top):
    entries = []
    for (tid, name, waiting), values in costs.items():
        normal, slow = [value / count / 1000 if count else None for value, count in zip(values, counts)]
        entries.append({"thread": trace.name(tid), "tid": tid, "name": name, "wait": waiting,
                        "within_ms": normal, "over_ms": slow,
                        "delta_ms": slow - normal if all(counts) else None})
    metric = "delta_ms" if all(counts) else "over_ms" if counts[1] else "within_ms"
    return heapq.nlargest(top, entries, key=lambda item: item[metric])


def wait_context(trace, waits, top):
    return [{"thread": trace.name(tid), "tid": tid, "name": name, "ms": sum(values) / 1000,
             "gpu_ms": values[0] / 1000, "other_cpu_only_ms": values[1] / 1000,
             "neither_ms": values[2] / 1000}
            for (tid, name), values in heapq.nlargest(top, waits.items(), key=lambda item: sum(item[1]))]


def concurrency_times(trace, frames, budget, top):
    begin, end = frames[0][1], frames[-1][2]
    streams = [exclusive_segments(tid, slices, begin, end) for tid, slices in trace.slices.items()]
    boundaries = ((start, None, None, frame_duration_ms(start, stop) > budget) for _, start, stop, _ in frames)
    streams.append(boundaries)
    streams.append(iter([(end, None, None, False)]))
    clocks = [0.0, 0.0]
    context = [0.0, 0.0, 0.0]
    counts = [0, 0]
    costs = collections.defaultdict(lambda: [0.0, 0.0])
    waits = collections.defaultdict(lambda: [0.0, 0.0, 0.0])
    overlap = collections.Counter()
    active = {}
    busy = gpu = 0
    previous = begin
    slow = False
    for now, tid, name, flag in heapq.merge(*streams, key=lambda event: event[0]):
        span = now - previous
        if span:
            clocks[slow] += span
            context[0 if gpu else 1 if busy else 2] += span
            overlap[slow, busy, bool(gpu)] += span
        previous = now
        if tid is None:
            if now < end:
                slow = flag
                counts[slow] += 1
            continue
        if tid in active:
            label, waiting, device, baseline, prior = active.pop(tid)
            gpu -= device
            busy -= not device and not waiting
            if clocks != baseline:
                totals = costs[tid, label, waiting]
                for index in range(2):
                    totals[index] += clocks[index] - baseline[index]
                if waiting:
                    totals = waits[tid, label]
                    for index in range(3):
                        totals[index] += context[index] - prior[index]
        if name is not None:
            device = trace.name(tid) == "gpu"
            waiting = flag and not device
            active[tid] = (name, waiting, device, clocks.copy(), context.copy())
            gpu += device
            busy += not device and not waiting
    return {"concurrency": [{"over": over, "busy_threads": workers, "gpu": device, "ms": span / 1000}
                            for (over, workers, device), span in sorted(overlap.items())],
            "phases": phase_deltas(trace, costs, counts, top), "waits": wait_context(trace, waits, top)}


def batch_delays(trace, frames, top):
    recorded = {}
    batches = {}
    duplicates = set()
    starts = [frame[1] for frame in frames]
    for tid, ts, duration, name, batch in trace.batched:
        if trace.name(tid) != "gpu":
            if batch not in recorded or ts + duration > recorded[batch][0]:
                recorded[batch] = (ts + duration, tid, name, ts)
        elif name == "batch":
            if batch in batches:
                duplicates.add(batch)
            batches[batch] = (ts, ts + duration)
    gaps = []
    negative = []
    unmatched = 0
    for batch, (start, end) in batches.items():
        if batch in duplicates:
            continue
        if batch not in recorded:
            unmatched += 1
            continue
        finish, tid, name, begin = recorded[batch]
        cpu = bisect.bisect_right(starts, finish) - 1
        gpu = bisect.bisect_right(starts, start) - 1
        inside = min(cpu, gpu) >= 0 and max(start, finish) < frames[-1][2]
        row = {"batch": batch, "thread": trace.name(tid), "tid": tid, "name": name,
               "cpu_end_ms": finish / 1000, "gpu_start_ms": start / 1000,
               "gap_ms": (start - finish) / 1000, "frame_shift": gpu - cpu if inside else None}
        if start < finish:
            row.update(cpu_start_ms=begin / 1000, gpu_end_ms=end / 1000, gpu_finished_before_cpu=end <= begin)
            negative.append(row)
        else:
            gaps.append(row)
    return {"matched": len(gaps) + len(negative), "gpu_only": unmatched,
            "cpu_only": len(recorded.keys() - batches.keys()), "ambiguous": len(duplicates),
            "negative": len(negative), "gpu_finished_before_cpu": sum(row["gpu_finished_before_cpu"] for row in negative),
            "gaps": heapq.nlargest(top, gaps, key=lambda row: row["gap_ms"]),
            "negative_gaps": heapq.nsmallest(top, negative, key=lambda row: row["gap_ms"])}


def frame_diagnostics(trace, end, budget, top):
    frames = [frame for frame in trace.frames(end) if frame[2] > frame[1]]
    if not frames:
        raise ValueError("--budget-ms needs at least one positive frame interval")
    return {"budget_ms": budget, "frames": len(frames), **hitch_runs(frames, budget, top),
            **concurrency_times(trace, frames, budget, top), "batches": batch_delays(trace, frames, top)}


def diagnostic_markdown(report):
    batches = report["batches"]
    lines = ["", f"## Frame budget of {report['budget_ms']:g} ms",
             f"{report['over_budget']} of {report['frames']} frames over budget in {report['runs']} runs, "
             f"{report['total_excess_ms']:.3f} ms total excess.",
             "Only retained slices are measured. Gaps do not establish idle time.", ""]
    for run in report["hitches"]:
        lines.append(f"- Presents {markdown_text(run['first'])} to {markdown_text(run['last'])} at {run['at_ms']:.3f} ms "
                     f"({run['frames']} frames), {run['excess_ms']:.3f} ms over budget, peak {run['peak_ms']:.3f} ms")
    sections = [
        ("Exclusive ms per frame", report["phases"],
         ("thread", "tid", "name", "wait", "within_ms", "over_ms", "delta_ms")),
        ("Recorded CPU and GPU overlap", report["concurrency"], ("over", "busy_threads", "gpu", "ms")),
        ("Wait time by concurrent activity (GPU takes priority)", report["waits"],
         ("thread", "tid", "name", "ms", "gpu_ms", "other_cpu_only_ms", "neither_ms")),
        ("Nonnegative gaps from last tagged CPU slice end to GPU batch start", batches["gaps"],
         ("batch", "thread", "tid", "name", "cpu_end_ms", "gpu_start_ms", "gap_ms", "frame_shift")),
        ("Negative gaps by magnitude (check CPU tags)", batches["negative_gaps"],
         ("batch", "thread", "tid", "name", "cpu_start_ms", "cpu_end_ms", "gpu_start_ms", "gpu_end_ms",
          "gap_ms", "frame_shift", "gpu_finished_before_cpu"))]
    for title, rows, fields in sections:
        lines.extend(["", f"### {title}", ""])
        if rows is batches["gaps"]:
            lines.extend([f"Matched IDs: {batches['matched']}. Negative gaps: {batches['negative']}. "
                          f"CPU-only IDs: {batches['cpu_only']}. Unique GPU-only IDs: {batches['gpu_only']}. "
                          f"Duplicate GPU IDs: {batches['ambiguous']}.",
                          "CPU tags can persist across scopes. Gaps do not measure submission latency.", ""])
        if rows is batches["negative_gaps"]:
            lines.extend(["The GPU started before the last tagged CPU slice ended. "
                          f"In {batches['gpu_finished_before_cpu']} of {batches['negative']} cases the GPU had "
                          "already finished when that slice began.", ""])
        if rows:
            lines.extend(["| " + " | ".join(field.replace("_", " ") for field in fields) + " |",
                          "|" + "---|" * len(fields)])
            for row in rows:
                values = [json.dumps(row[field], ensure_ascii=False) if field == "batch" else row[field]
                          for field in fields]
                lines.append("| " + " | ".join("-" if value is None else f"{value:.3f}" if isinstance(value, float)
                                               else table_cell(value) for value in values) + " |")
        else:
            lines.append("No rows to display.")
    return "\n".join(lines) + "\n"


def nonnegative_integer(value):
    number = int(value)
    if number < 0:
        raise argparse.ArgumentTypeError("must be a nonnegative integer")
    return number


def main(arguments=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description=DESCRIPTION)
    parser.add_argument("trace", help="aps5-trace-*.json.gz (or .json), or a .jsonl summary file with APS5_TRACE_SUMMARY_EVERY lines")
    parser.add_argument("--summary", help="require a matching record in this file (default: try aps5-summary.jsonl next to the trace)")
    parser.add_argument("--stacks", help="collapsed-stack file of APS5_SAMPLE_WORKER (<file stem>.collapsed.txt)")
    parser.add_argument("--thread", action="append", default=[], metavar="NAME",
                        help="include event tracks with this exact thread name; repeat to select several tracks")
    parser.add_argument("--frames", type=nonnegative_integer, default=5, help="slowest frames to list (default 5)")
    parser.add_argument("--top", type=nonnegative_integer, default=10, help="entries per list (default 10)")
    parser.add_argument("--json", action="store_true", help="print the digest as JSON")
    parser.add_argument("--budget-ms", type=positive_budget, help="analyse frame overruns, exclusive costs, overlap, waits and batch gaps")
    options = parser.parse_args(arguments)
    interval_input = options.trace.lower().endswith(".jsonl")
    if options.budget_ms is not None and interval_input:
        parser.error("--budget-ms requires an event trace")
    if options.summary and interval_input:
        parser.error("--summary requires an event trace, not interval summaries")
    if options.summary:
        try:
            summary_path = resolve_summary_path(options.summary)
        except ValueError as error:
            parser.error(str(error))
        if not summary_path.is_file():
            parser.error(f"summary file not found: {options.summary}")
    if options.thread and interval_input:
        parser.error("--thread requires an event trace, not interval summaries")
    if options.stacks and interval_input:
        parser.error("--stacks requires an event trace, not interval summaries")
    if interval_input:
        try:
            intervals_path = resolve_summary_path(options.trace)
        except ValueError as error:
            parser.error(str(error))
        if not intervals_path.is_file():
            parser.error(f"summary file not found: {options.trace}")
        result = digest_intervals(load_intervals(options.trace))
        sys.stdout.write(json.dumps(result, indent=1) + "\n" if options.json else markdown_intervals(result))
        return 0
    try:
        stacks = load_stacks(options.stacks) if options.stacks else None
    except (OSError, ValueError) as error:
        parser.error(str(error))
    trace = load_trace(options.trace)
    if options.thread:
        trace.select_threads(options.thread)
    summary = load_summary(options.summary, options.trace)
    if options.summary and summary is None:
        parser.error(f"{options.summary}: no summary record for {Path(options.trace).name}")
    try:
        result = digest(trace, summary, stacks, options.frames, options.top)
        if options.thread:
            result["thread_filter"] = sorted(set(options.thread))
        if options.budget_ms is not None:
            end = trace.summary_end(summary)
            result["diagnostics"] = frame_diagnostics(trace, end, options.budget_ms, options.top)
        output = json.dumps(result, indent=1) + "\n" if options.json else markdown(result)
        if not options.json and "diagnostics" in result:
            output += diagnostic_markdown(result["diagnostics"])
    except KeyError as error:
        parser.exit(2, f"FAIL: the summary line has no {error} field\n")
    sys.stdout.write(output)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (EOFError, OSError, ValueError, zlib.error) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        sys.exit(2)
