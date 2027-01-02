import argparse
import errno
import heapq
import html
import io
import math
import os
import re
import sys
import unicodedata
import zlib
from collections import Counter, defaultdict
from decimal import Decimal, InvalidOperation, localcontext
from itertools import chain, islice
from pathlib import Path

import trace_digest

DESCRIPTION = """Timeline of an APS5_TRACE_FRAMES / APS5_TRACE_SECONDS capture (aps5-trace-*.json.gz) as one standalone
HTML file. Each thread has a track with a row for each visible nesting depth. Hover a slice for its name,
duration and thread ID. The Presents track marks frame boundaries across the capture, even with --thread.
Slices and presents are limited to --from-ms and --to-ms. At most --max-slices slice bars are drawn, longest
first, and the page says how many were left out.

The page reports buffer-full losses for the selected threads over the full capture, including losses outside the
displayed window. Gaps may contain unrecorded work."""

LABEL_WIDTH = 120
ROW_HEIGHT = 18
INVALID_XML_TEXT = re.compile(r"[\x00-\x08\x0b\x0c\x0e-\x1f\ufffe\uffff]")


def window_slices(trace, start_us, end_us, threads=None):
    return list(iter_window_slices(trace, start_us, end_us, threads))


def add_time(left_us, right_us):
    left_ns, right_ns = round(left_us * 1000), round(right_us * 1000)
    if left_ns / 1000 == left_us and right_ns / 1000 == right_us:
        return (left_ns + right_ns) / 1000
    return float(Decimal(str(left_us)) + Decimal(str(right_us)))


def trace_end(trace):
    return max(chain(
        (add_time(ts, dur) for slices in trace.slices.values() for ts, dur, _, _, _ in slices),
        trace.frame_boundaries(),
        (ts for counters in trace.folded.values() for ts, _ in counters),
        (ts for _, ts, _ in trace.losses),
    ), default=0.0)


def iter_window_slices(trace, start_us, end_us, threads=None):
    for tid, slices in trace.slices.items():
        name = trace.name(tid)
        if threads and name not in threads:
            continue
        if slices and slices[-1][0] >= end_us:
            lower, upper = 0, len(slices)
            while lower < upper:
                middle = (lower + upper) // 2
                if slices[middle][0] < end_us:
                    lower = middle + 1
                else:
                    upper = middle
            slices = islice(slices, lower)
        for ts, dur, slice_name, depth, _ in slices:
            finish = add_time(ts, dur)
            if finish <= start_us:
                continue
            begin = max(ts, start_us)
            end = min(finish, end_us)
            if end > begin:
                clipped = [edge for edge, cut in (("left", ts < start_us), ("right", finish > end_us)) if cut]
                visible_dur = add_time(end, -begin) if clipped else dur
                yield {"thread": name, "tid": tid, "ts": begin, "dur": visible_dur,
                       "name": slice_name, "depth": depth, "full_dur": dur,
                       "clipped": None if not clipped else "both" if len(clipped) == 2 else clipped[0]}


def label_width(label):
    return 7 * sum(2 if unicodedata.east_asian_width(char) in ("W", "F") else 1 for char in label)


def layout(slices, start_us, end_us, width_px, max_slices=5000, presents=()):
    span = add_time(end_us, -start_us)
    visible_presents = [present for present in presents if start_us <= present[0] <= end_us]
    rows = set()
    visible = 0

    def count_slices():
        nonlocal visible
        for slice_ in slices:
            rows.add((slice_["thread"], slice_["tid"]))
            visible += 1
            yield slice_

    counted = count_slices()
    kept = heapq.nlargest(max_slices + 1, counted, key=lambda slice_: slice_["dur"]) if span > 0 else []
    for _ in counted:
        pass
    tied = False
    if kept and len(kept) > max_slices:
        omitted = kept.pop()
        tied = bool(kept) and kept[-1]["dur"] == omitted["dur"]
    depths = {thread: set() for thread in rows}
    for slice_ in kept:
        depths[(slice_["thread"], slice_["tid"])].add(slice_["depth"])
    name_counts = Counter(name for name, _ in rows)
    if visible_presents:
        name_counts["Presents"] += 1
    threads = []
    row_y = {}
    next_y = ROW_HEIGHT if visible_presents else 0
    axis_x = LABEL_WIDTH
    for (name, tid), levels in sorted(depths.items()):
        label = name
        if name_counts[name] > 1:
            base = f"{name} (tid {tid})"
            label = base
            suffix = 2
            while label in name_counts:
                label = f"{base} #{suffix}"
                suffix += 1
        threads.append((label, next_y))
        axis_x = max(axis_x, label_width(label) + 6)
        for row, depth in enumerate(sorted(levels)):
            row_y[(name, tid, depth)] = next_y + row * ROW_HEIGHT
        next_y += max(len(levels), 1) * ROW_HEIGHT

    markers = [(axis_x + add_time(ts, -start_us) / (span or 1) * width_px, ts, number)
               for ts, number in visible_presents]
    bars = []
    for slice_ in kept:
        offset = min(add_time(slice_["ts"], -start_us) / span * width_px, width_px - 1)
        w = min(max(slice_["dur"] / span * width_px, 1.0), width_px - offset)
        x = axis_x + offset
        bars.append({"thread": slice_["thread"], "tid": slice_["tid"], "name": slice_["name"],
                     "ms": slice_["dur"] / 1000.0, "full_ms": slice_["full_dur"] / 1000.0,
                     "clipped": slice_["clipped"], "x": x, "w": w,
                     "y": row_y[(slice_["thread"], slice_["tid"], slice_["depth"])]})
    return {"threads": threads, "bars": bars, "presents": markers, "left_out": visible - len(kept), "tied": tied,
            "width": width_px + axis_x, "height": max(next_y, ROW_HEIGHT)}


def escape_text(value):
    return html.escape(INVALID_XML_TEXT.sub("\ufffd", value))


def format_ms(milliseconds):
    text = f"{milliseconds:.6f}"
    if abs(float(text) - milliseconds) > math.ulp(milliseconds):
        return str(milliseconds)
    whole, fraction = text.split(".")
    return f"{whole}.{fraction.rstrip('0').ljust(3, '0')}"


def svg(laid):
    parts = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{laid["width"]}" height="{laid["height"]}">']
    if laid["presents"]:
        parts.append('<text x="2" y="13" font-size="11">Presents</text>')
    markers = defaultdict(list)
    for x, ts, number in laid["presents"]:
        name = "Present" if number is None else f"Present {number}"
        markers[f"{x:.2f}"].append(f"{name} at {format_ms(ts / 1000.0)} ms")
    for x, labels in markers.items():
        title = escape_text("\n".join(labels))
        parts.append(f'<line x1="{x}" x2="{x}" y1="2" y2="{ROW_HEIGHT - 2}" stroke="#a34425" stroke-width="2"><title>{title}</title></line>')
    for name, y in laid["threads"]:
        parts.append(f'<text x="2" y="{y + 13}" font-size="11" font-family="monospace" '
                     f'textLength="{label_width(name)}" lengthAdjust="spacingAndGlyphs">{escape_text(name)}</text>')
    rectangles = defaultdict(list)
    for bar in laid["bars"]:
        duration = format_ms(bar["ms"])
        if bar["clipped"] is None:
            label = f'{bar["name"]} ({duration} ms), tid {bar["tid"]}'
        else:
            edge = {"left": "its left edge", "right": "its right edge", "both": "both edges"}[bar["clipped"]]
            label = (f'{bar["name"]} ({duration} ms visible of {format_ms(bar["full_ms"])} ms, '
                     f'clipped at {edge}), tid {bar["tid"]}')
        bounds = (f'{bar["x"]:.2f}', bar["y"] + 2, f'{bar["w"]:.2f}')
        rectangles[bounds].append(label)
    for (x, y, width), labels in rectangles.items():
        title = escape_text("\n".join(labels))
        parts.append(f'<rect x="{x}" y="{y}" width="{width}" height="{ROW_HEIGHT - 4}" fill="#4a7fc1"><title>{title}</title></rect>')
    parts.append("</svg>")
    return "".join(parts)


def page(svg_text, title, notes):
    note_items = "".join(f"<li>{escape_text(note)}</li>" for note in notes)
    return ("<!doctype html>\n<html><head><meta charset=\"utf-8\"><title>" + escape_text(title) + "</title>"
            "<style>body{font-family:sans-serif;margin:16px}svg{display:block;background:#f6f6f6}</style></head><body>"
            "<h1>" + escape_text(title) + "</h1><ul>" + note_items + "</ul>" + svg_text + "</body></html>\n")


def nonnegative_number(value):
    try:
        number = float(value)
        milliseconds = Decimal(value)
    except (ValueError, InvalidOperation):
        raise argparse.ArgumentTypeError("must be a non-negative number below 1e300")
    if not math.isfinite(number) or milliseconds < 0 or number >= 1e300:
        raise argparse.ArgumentTypeError("must be a non-negative number below 1e300")
    return milliseconds


def microseconds(milliseconds):
    with localcontext() as context:
        context.prec = len(milliseconds.as_tuple().digits)
        return float(milliseconds.scaleb(3))


def positive_integer(value):
    try:
        number = int(value)
    except ValueError:
        raise argparse.ArgumentTypeError("must be a positive integer")
    if number < 1:
        raise argparse.ArgumentTypeError("must be a positive integer")
    return number


def pixel_width(value):
    number = positive_integer(value)
    if number > sys.float_info.max:
        raise argparse.ArgumentTypeError("width must fit in a finite floating-point number")
    return number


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


def main(arguments=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description=DESCRIPTION)
    parser.add_argument("trace", type=Path, help="aps5-trace-*.json.gz or .json")
    parser.add_argument("-o", "--output", type=Path, help="HTML file to write (default: the trace name with .html)")
    parser.add_argument("--from-ms", type=nonnegative_number, default=Decimal(0), help="start of the window, in ms from the trace start")
    parser.add_argument("--to-ms", type=nonnegative_number, help="end of the window, in ms (default: the end of the trace)")
    parser.add_argument("--thread", action="append", default=[], metavar="NAME", help="draw only threads with this name; repeat to select several")
    parser.add_argument("--max-slices", type=positive_integer, default=5000, help="bars to draw, longest first (default 5000)")
    parser.add_argument("--width", type=pixel_width, default=1000, help="width of the time axis in pixels (default 1000)")
    options = parser.parse_args(arguments)
    try:
        trace = trace_digest.load_trace(options.trace, include_batches=False)
    except (EOFError, OSError, zlib.error) as error:
        raise ValueError(f"{options.trace}: {error}") from error
    start_us = microseconds(options.from_ms)
    end_us = trace_end(trace) if options.to_ms is None else microseconds(options.to_ms)
    if options.thread:
        trace.select_threads(options.thread)
    if end_us < start_us:
        raise ValueError("window end must be at or after its start")
    slices = iter_window_slices(trace, start_us, end_us, options.thread)
    laid = layout(slices, start_us, end_us, options.width, options.max_slices, trace.presents)
    notes = [f"window {format_ms(start_us / 1000.0)} to {format_ms(end_us / 1000.0)} ms, "
             f"{len(laid['threads'])} threads, {len(laid['bars'])} bars"]
    if trace.losses:
        lost = sum(events_lost for _, _, events_lost in trace.losses)
        notes.append(f"Incomplete trace: {lost} events lost. Gaps may contain unrecorded work.")
        for tid, ts, events_lost in trace.losses:
            thread = f"{trace.name(tid)} (tid {tid})" if tid in trace.threads else trace.name(tid)
            notes.append(f"{thread}: buffer full at {format_ms(ts / 1000.0)} ms; {events_lost} events lost across the capture.")
    if laid["left_out"]:
        noun = "slice" if laid["left_out"] == 1 else "slices"
        if laid["tied"]:
            notes.append(f"{laid['left_out']} {noun} left out by --max-slices. Visible durations tied at the cutoff.")
        else:
            notes.append(f"{laid['left_out']} shorter {noun} left out by --max-slices")
    if not laid["presents"]:
        notes.append("No presents recorded in this window.")
    output = options.output or options.trace.with_suffix(".html")
    if output.absolute() == options.trace.absolute() or (output.exists() and output.samefile(options.trace)):
        raise ValueError("output must not overwrite the input trace")
    output.write_text(page(svg(laid), options.trace.name, notes), encoding="utf-8", errors="backslashreplace")
    write_stdout(f"wrote {output}\n")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (EOFError, OSError, ValueError, zlib.error) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        sys.exit(2)
