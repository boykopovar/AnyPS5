import argparse
import errno
import gzip
import json
import math
import os
import statistics
import sys
import zlib
from pathlib import Path

import trace_digest

DESCRIPTION = """Compares two APS5_TRACE_FRAMES / APS5_TRACE_SECONDS captures (aps5-trace-*.json.gz) per frame: the busy
and wait time of each thread, and the largest slices of either capture. A thread or slice present in one capture
counts as zero in the other. Times are per frame, so captures with different frame counts compare directly.

The deltas are B minus A. A capture's digest is built by trace_digest.py, so the same caveats apply: buffer-full
losses make the slice timings describe retained events only. Use --a-frames or --b-frames to select the matching
scene in each capture. Both captures need at least one complete frame between recorded presents."""


class FrameWindowError(ValueError):
    pass


def select_scene_presents(trace, path, window):
    start, count = window
    if start < 0 or count <= 0:
        raise FrameWindowError(f"{path}: a frame window needs a nonnegative start and a positive count")
    end = start + count
    bounds = trace.frame_boundaries()
    available = max(0, len(bounds) - 1)
    if end > available:
        raise FrameWindowError(f"{path}: frame window {start}:{count} exceeds the complete frame count of {available}")
    trace.presents = trace.presents[start:end]
    trace.window_end = bounds[end]
    return {"start": start, "count": count, "start_ms": bounds[start] / 1000, "end_ms": bounds[end] / 1000}


def digest_capture(path, window):
    try:
        trace = trace_digest.load_trace(path, include_batches=False)
    except (EOFError, gzip.BadGzipFile, zlib.error) as error:
        raise ValueError(f"{path}: {error}") from error
    selected = select_scene_presents(trace, path, window) if window is not None else None
    bounds = trace.frame_boundaries()
    if any(left >= right for left, right in zip(bounds, bounds[1:])):
        raise FrameWindowError(f"{path}: compared frames need strictly increasing present timestamps")
    durations = [(right - left) / 1000 for left, right in zip(bounds, bounds[1:])]
    return trace_digest.digest(trace, None, None, 0, None), selected, durations


class CaptureLossError(ValueError):
    pass


def refuse_lost_events(side, path, digest):
    if not digest.get("trace_incomplete"):
        return
    lost = sum(loss["events_lost"] for loss in digest.get("event_loss", []))
    detail = f"{lost} events lost" if lost else "reports dropped events"
    raise CaptureLossError(f"{side} capture {path} {detail}; --strict-loss refuses timings from incomplete captures")


def compare(a_path, b_path, top=10, *, a_frames=None, b_frames=None, direction="both", coverage=False,
            strict_loss=False, pacing=False):
    a, a_window, a_durations = digest_capture(a_path, a_frames)
    b, b_window, b_durations = digest_capture(b_path, b_frames)
    if strict_loss:
        refuse_lost_events("A", a_path, a)
        refuse_lost_events("B", b_path, b)
    windowed = a_window is not None or b_window is not None
    for path, digest in ((a_path, a), (b_path, b)):
        if not digest["frames"]:
            raise FrameWindowError(f"{path}: comparison needs at least one complete frame in each capture")

    a_threads = thread_timings(a["threads"])
    b_threads = thread_timings(b["threads"])
    threads = []
    for name in sorted(a_threads.keys() | b_threads.keys()):
        left = a_threads.get(name, {})
        right = b_threads.get(name, {})
        busy_a = left.get("busy_ms_per_frame", 0.0)
        busy_b = right.get("busy_ms_per_frame", 0.0)
        wait_a = left.get("wait_ms_per_frame", 0.0)
        wait_b = right.get("wait_ms_per_frame", 0.0)
        threads.append({"thread": name, "a_busy_ms_per_frame": busy_a, "b_busy_ms_per_frame": busy_b,
                        "busy_delta_ms_per_frame": busy_b - busy_a,
                        "a_wait_ms_per_frame": wait_a, "b_wait_ms_per_frame": wait_b,
                        "wait_delta_ms_per_frame": wait_b - wait_a})

    a_slices = {row["name"]: row["ms"] for row in a["top_slices_ms_per_frame"]}
    b_slices = {row["name"]: row["ms"] for row in b["top_slices_ms_per_frame"]}
    slices = []
    for name in a_slices.keys() | b_slices.keys():
        slice_a = a_slices.get(name, 0.0)
        slice_b = b_slices.get(name, 0.0)
        slices.append({"name": name, "a_ms_per_frame": slice_a, "b_ms_per_frame": slice_b, "delta_ms_per_frame": slice_b - slice_a})
    if direction == "increase":
        slices = [row for row in slices if row["delta_ms_per_frame"] > 0]
    elif direction == "decrease":
        slices = [row for row in slices if row["delta_ms_per_frame"] < 0]
    slices.sort(key=lambda row: (-abs(row["delta_ms_per_frame"]), row["name"]))

    result = {"a": str(a_path), "b": str(b_path), "frames": {"a": a["frames"], "b": b["frames"]},
              "threads": threads, "slices": slices[:top]}
    if windowed:
        result["windows"] = {"a": a_window, "b": b_window}
    event_loss = {"a": a.get("event_loss", []), "b": b.get("event_loss", [])}
    if windowed or any(event_loss.values()):
        result["event_loss"] = event_loss
    if coverage:
        result["coverage"] = coverage_section(a, b)
    if pacing:
        result["pacing"] = pacing_section(a_durations, b_durations)
    return result


def pacing_section(a_durations, b_durations):
    sides = {}
    for side, durations in (("a", a_durations), ("b", b_durations)):
        sides[side] = {"frames": len(durations), "median_ms": statistics.median(durations),
                       "mean_ms": math.fsum(durations) / len(durations), "max_ms": max(durations)}
    delta = {key: sides["b"][key] - sides["a"][key] for key in ("median_ms", "mean_ms", "max_ms")}
    return {"a": sides["a"], "b": sides["b"], "delta": delta}


def coverage_section(a, b):
    sides = {}
    for side, digest in (("a", a), ("b", b)):
        rows = [row for row in digest["threads"] if "untraced_ms_per_frame" in row or "folded_ms_per_frame" in row]
        sides[side] = {"missing": not digest["threads"],
                       "threads": len({row["thread"] for row in rows}),
                       "untraced_ms_per_frame": sum(row.get("untraced_ms_per_frame", 0.0) for row in rows),
                       "folded_ms_per_frame": sum(row.get("folded_ms_per_frame", 0.0) for row in rows)}
    delta = {key: sides["b"][key] - sides["a"][key] for key in ("untraced_ms_per_frame", "folded_ms_per_frame")}
    return {"a": sides["a"], "b": sides["b"], "delta": delta}


def thread_timings(rows):
    timings = {}
    for row in rows:
        totals = timings.setdefault(row["thread"], {"busy_ms_per_frame": 0.0, "wait_ms_per_frame": 0.0})
        totals["busy_ms_per_frame"] += row["busy_ms_per_frame"]
        totals["wait_ms_per_frame"] += row["wait_ms_per_frame"]
    return timings


def markdown(result):
    lines = [f"Frames: A {result['frames']['a']}, B {result['frames']['b']}"]
    windows = result.get("windows", {})
    event_loss = result.get("event_loss", {})
    if windows or any(event_loss.values()):
        lines.append("")
        for side in ("a", "b"):
            if side in windows:
                window = windows[side]
                description = (f"{window['start']}:{window['count']} ({window['start_ms']:g} to {window['end_ms']:g} ms in the capture)"
                               if window is not None else "whole capture")
                lines.append(f"- {side.upper()} window: {description}")
            elif event_loss.get(side):
                lines.append(f"- {side.upper()} capture:")
            for loss in event_loss.get(side, []):
                name = trace_digest.markdown_text(loss["thread"])
                lines.append(f"  - {name}: {loss['events_lost']} events lost; buffer full at {loss['at_ms']:g} ms in the capture.")
        if any(event_loss.values()):
            lines += ["", "Timings describe retained events only. Loss markers refer to the original captures."]
    if "pacing" in result:
        pacing = result["pacing"]
        lines += ["", "| side | frames | median ms | mean ms | max ms |", "| --- | ---: | ---: | ---: | ---: |"]
        for side in ("a", "b"):
            entry = pacing[side]
            lines.append(f"| {side.upper()} | {entry['frames']} | {entry['median_ms']:.3f} | {entry['mean_ms']:.3f} | "
                         f"{entry['max_ms']:.3f} |")
        delta = pacing["delta"]
        lines.append(f"| delta | | {delta['median_ms']:+.3f} | {delta['mean_ms']:+.3f} | {delta['max_ms']:+.3f} |")
    if "coverage" in result:
        coverage = result["coverage"]
        lines += ["", "| side | untraced ms/frame | folded ms/frame | threads |", "| --- | ---: | ---: | ---: |"]
        for side in ("a", "b"):
            entry = coverage[side]
            note = " (missing: no thread timings)" if entry["missing"] else ""
            lines.append(f"| {side.upper()}{note} | {entry['untraced_ms_per_frame']:.3f} | "
                         f"{entry['folded_ms_per_frame']:.3f} | {entry['threads']} |")
        lines.append(f"| delta | {coverage['delta']['untraced_ms_per_frame']:+.3f} | "
                     f"{coverage['delta']['folded_ms_per_frame']:+.3f} |  |")
    lines += ["", "| thread | A busy ms/frame | B busy ms/frame | delta busy | A wait ms/frame | B wait ms/frame | delta wait |",
              "| --- | ---: | ---: | ---: | ---: | ---: | ---: |"]
    for row in result["threads"]:
        name = trace_digest.table_cell(row["thread"])
        lines.append(f"| {name} | {row['a_busy_ms_per_frame']:.3f} | {row['b_busy_ms_per_frame']:.3f} | {row['busy_delta_ms_per_frame']:+.3f} | "
                     f"{row['a_wait_ms_per_frame']:.3f} | {row['b_wait_ms_per_frame']:.3f} | {row['wait_delta_ms_per_frame']:+.3f} |")
    lines += ["", "| slice | A ms/frame | B ms/frame | delta |", "| --- | ---: | ---: | ---: |"]
    for row in result["slices"]:
        name = trace_digest.table_cell(row["name"])
        lines.append(f"| {name} | {row['a_ms_per_frame']:.3f} | {row['b_ms_per_frame']:.3f} | {row['delta_ms_per_frame']:+.3f} |")
    return "\n".join(lines) + "\n"


def nonnegative_integer(value):
    try:
        number = int(value)
    except ValueError:
        raise argparse.ArgumentTypeError("must be a nonnegative integer")
    if number < 0:
        raise argparse.ArgumentTypeError("must be a nonnegative integer")
    return number


def frame_window(value):
    try:
        start, count = map(int, value.split(":"))
    except ValueError:
        raise argparse.ArgumentTypeError("must be START:COUNT") from None
    if start < 0 or count <= 0:
        raise argparse.ArgumentTypeError("needs a nonnegative start and a positive count")
    return start, count


def main(arguments=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description=DESCRIPTION)
    parser.add_argument("a", type=Path, help="the baseline capture (aps5-trace-*.json.gz or .json)")
    parser.add_argument("b", type=Path, help="the capture to compare with the baseline")
    parser.add_argument("--a-frames", type=frame_window, metavar="START:COUNT",
                        help="baseline scene window, starting at a zero-based complete frame (default: whole capture)")
    parser.add_argument("--b-frames", type=frame_window, metavar="START:COUNT",
                        help="candidate scene window, starting at a zero-based complete frame (default: whole capture)")
    parser.add_argument("--top", type=nonnegative_integer, default=10, help="slices to list (default 10)")
    parser.add_argument("--direction", choices=("both", "increase", "decrease"), default="both",
                        help="rank slices that grew, shrank or both (zero changes are left out unless both; "
                             "the thread table is always complete)")
    parser.add_argument("--pacing", action="store_true",
                        help="add the median, mean and maximum frame duration per side and the signed B - A differences")
    parser.add_argument("--strict-loss", action="store_true",
                        help="refuse either whole source capture that reports lost or dropped events, naming the side, "
                             "path and dropped count, before writing any output")
    parser.add_argument("--coverage", action="store_true",
                        help="add untraced and folded time per side, their deltas and the contributing thread counts")
    parser.add_argument("--json", action="store_true", help="print the comparison as JSON")
    options = parser.parse_args(arguments)
    try:
        result = compare(options.a, options.b, options.top, a_frames=options.a_frames, b_frames=options.b_frames,
                         direction=options.direction, coverage=options.coverage, strict_loss=options.strict_loss,
                         pacing=options.pacing)
    except (FrameWindowError, CaptureLossError) as error:
        parser.error(str(error))
    if sys.stdout is None:
        return 0
    output = json.dumps(result, indent=1) + "\n" if options.json else markdown(result)
    try:
        sys.stdout.write(output)
        sys.stdout.flush()
    except OSError as error:
        if not (isinstance(error, BrokenPipeError) or (sys.platform == "win32" and error.errno == errno.EINVAL)):
            raise
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            os.dup2(devnull, sys.stdout.fileno())
        except (AttributeError, OSError, ValueError):
            pass
        finally:
            os.close(devnull)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (EOFError, OSError, ValueError, zlib.error) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        sys.exit(2)
