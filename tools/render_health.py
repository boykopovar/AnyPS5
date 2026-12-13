"""Inspect a run report with ordered BMP dumps and optional capture log.

Example: render_health.py report.json first.bmp last.bmp --capture draw.log
Pass --baseline old.json --previous old.bmp to compare earlier output.
Samples cover only supplied frames. A selected target does not prove a write.
The high byte of 32-bit RGB BMPs can be padding, so zeroes are reported
separately from visible colour. No image data is emitted.
"""

import argparse
import hashlib
import json
import re
import struct
from collections import Counter
from pathlib import Path

from run_report_summary import read_report, validate_report


def sample(data):
    if len(data) < 54 or data[:2] != b"BM":
        raise ValueError("expected a BMP dump")
    offset, size, width, height, planes, bits, compression = struct.unpack_from("<IIiiHHI", data, 10)
    channels = bits // 8
    stride = (width * channels + 3) & ~3
    if (size < 40 or offset < 14 + size or width <= 0 or not height or planes != 1 or bits not in (24, 32)
            or compression or offset + stride * (abs(height) - 1) + width * channels > len(data)):
        raise ValueError("unsupported or incomplete BMP")
    digest = hashlib.sha256(struct.pack("<II", width, abs(height)))
    first = data[offset:offset + 3]
    black = uniform = True
    zero_high = True if channels == 4 else None
    for y in range(abs(height)):
        start = offset + (height - 1 - y if height > 0 else y) * stride
        row = data[start:start + width * channels]
        for c in range(3):
            plane = row[c::channels]
            digest.update(plane)
            black = black and not any(plane)
            uniform = uniform and plane == bytes([first[c]]) * width
        if zero_high:
            zero_high = not any(row[3::4])
    return dict(rgb=digest.hexdigest(), uniform=uniform, black=black, zero_high_byte=zero_high)


def capture_stats(lines):
    events = Counter()
    submissions = set()
    targets = set()
    for line in lines:
        match = re.search(r"\b(draw-[a-z-]+) (?:token|submission)=", line)
        if not match:
            continue
        events[match[1]] += 1
        submission = re.search(r"\bsubmission=(\d+)", line)
        if submission:
            submissions.add(submission[1])
        if match[1] == "draw-selected":
            target = re.search(r"\btarget=([0-9a-fA-F]+)\b", line)
            if target and int(target[1], 16):
                targets.add(int(target[1], 16))
    return dict(events=events, draw_submissions=len(submissions), selected_targets=len(targets))


def analyze_rendering(report, samples, capture=None):
    validate_report(report)
    coverage = report["coverage"]
    run = report["run"]
    frames = run.get("framesPresented") if coverage["milestones"] else None
    first = run.get("milestones", {}).get("firstDraw") if coverage["milestones"] else None
    failures = report["shaders"].get("failed") if coverage["shaders"] else None
    investigate = []
    if frames == 0:
        investigate.append("before first draw" if first is None else "draw to first present")
    if failures:
        investigate.append("shader failures")
    if capture and any(k.endswith(("-failed", "-refused", "-error")) for k in capture["events"]):
        investigate.append("draw failures")
    distinct = len({s["rgb"] for s in samples})
    if samples and all(s["uniform"] for s in samples):
        investigate.append("clear colour, target selection and presentation source")
    elif len(samples) > 1 and distinct == 1:
        investigate.append("unchanged output or static scene")
    return dict(presents=frames, first_draw_s=first, shader_failures=failures, capture=capture,
                partial=run["recovered"] or run["incomplete"], samples=len(samples), distinct_rgb=distinct,
                black=sum(s["black"] for s in samples), uniform=sum(s["uniform"] for s in samples),
                zero_high_byte=sum(s["zero_high_byte"] is True for s in samples), investigate=investigate)


def compare_samples(previous, current):
    compared = min(len(previous), len(current))
    return dict(
        compared_samples=compared,
        unpaired_baseline=len(previous) - compared,
        unpaired_current=len(current) - compared,
        changed_indices=[i for i, (a, b) in enumerate(zip(previous, current)) if a["rgb"] != b["rgb"]],
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    parser.add_argument("frames", type=Path, nargs="*")
    parser.add_argument("--capture", type=Path)
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--previous", nargs="+", default=[], type=Path)
    args = parser.parse_args()
    try:
        stats = None
        if args.capture:
            with args.capture.open(encoding="utf-8", errors="replace") as source:
                stats = capture_stats(source)
        current = [sample(p.read_bytes()) for p in args.frames]
        report = read_report(args.report)
        result = dict(current=analyze_rendering(report, current, stats))
        if args.baseline:
            previous = [sample(p.read_bytes()) for p in args.previous]
            old = read_report(args.baseline)
            title = report["game"].get("titleId")
            if not isinstance(title, str) or not title.strip() or title != old["game"].get("titleId"):
                raise ValueError("expected known, matching title IDs")
            result["baseline"] = analyze_rendering(old, previous)
            result.update(compare_samples(previous, current))
        elif args.previous:
            parser.error("--previous requires --baseline")
        print(json.dumps(result, indent=2))
    except (OSError, ValueError, TypeError, KeyError, AttributeError, OverflowError, RecursionError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
