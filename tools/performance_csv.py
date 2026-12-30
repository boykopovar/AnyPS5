import argparse
import csv
import errno
import io
import os
import re
import sys
from pathlib import Path

import performance_compare

DANGEROUS_TRIGGER = re.compile(r"^\s*([\t\r\n]|[=+\-@\uff1d\uff0b\uff0d\uff20])")


def safe_cell(value):
    if isinstance(value, str) and DANGEROUS_TRIGGER.match(value):
        return "\t" + value
    return value


def configuration_cell(value):
    if value is None:
        return "<missing>"
    if isinstance(value, str) and (value == "<missing>" or value.startswith("\\")):
        return "\\" + value
    return value


INTERVAL_UNITS = {
    "count": "count", "total_ms": "ms", "mean_ms": "ms", "p50_ms": "ms", "p90_ms": "ms", "p95_ms": "ms",
    "p99_ms": "ms", "p99_9_ms": "ms", "max_ms": "ms", "one_pct_low_fps": "fps",
    "one_pct_low_samples": "count",
    "hitches_50ms": "count", "hitches_100ms": "count",
    "hitches_50ms_per_min": "events/min", "hitches_100ms_per_min": "events/min",
}


def render_csv(report, spreadsheet_safe=False):
    cell = safe_cell if spreadsheet_safe else lambda value: value
    output = io.StringIO(newline="")
    writer = csv.writer(output, quoting=csv.QUOTE_NONNUMERIC if spreadsheet_safe else csv.QUOTE_MINIMAL)
    writer.writerow(("kind", "name", "unit", "baseline", "candidate", "change", "change_pct"))
    for field, unit in (("commit", ""), ("trace", ""), ("presents", "count")):
        writer.writerow(("capture", cell(field), cell(unit), cell(report["baseline"][field]),
                         cell(report["candidate"][field]), "", ""))
    writer.writerow(("capture", "window.ms", "ms", cell(report["baseline"]["window"]["ms"]),
                     cell(report["candidate"]["window"]["ms"]), "", ""))
    for kind, key, unit in (("metric", "metrics_ms", "ms"), ("phase", "top_phases_ms_per_frame", "ms/frame"),
                            ("worker", "worker_busy_pct", "%")):
        for name, values in report[key].items():
            row_unit = "ms/present" if kind == "metric" and name == "gpu_busy_ms_per_present" else unit
            writer.writerow((cell(kind), cell(name), cell(row_unit), *(cell(values[field]) for field in ("baseline", "candidate", "change", "change_pct"))))
    graphics = report.get("graphics_track", {})
    if any(values["baseline"] is not None or values["candidate"] is not None for values in graphics.values()):
        for name, values in graphics.items():
            unit = "MiB/present" if name == "copy_mib" else "count/present"
            writer.writerow(("graphics", cell(name), unit, *(cell(values[field]) for field in ("baseline", "candidate", "change", "change_pct"))))
    cpu = report.get("cpu_ms_per_present")
    if cpu is not None:
        rows = [("process", cpu["process"]), *(("thread " + name, values) for name, values in cpu["threads"].items())]
        for name, values in rows:
            writer.writerow(("cpu", cell(name), "ms/present", *(cell(values[field]) for field in ("baseline", "candidate", "change", "change_pct"))))
    intervals = report.get("frame_intervals")
    if intervals is not None:
        for name, values in intervals["deltas"].items():
            writer.writerow(("interval", cell(name), INTERVAL_UNITS[name], *(cell(values[field]) for field in ("baseline", "candidate", "change", "change_pct"))))
    for name, values in report["configuration_differences"].items():
        writer.writerow(("configuration", cell(name), "", cell(configuration_cell(values["baseline"])),
                         cell(configuration_cell(values["candidate"])), "", ""))
    for note in report["notes"]:
        writer.writerow(("note", cell(note), "", "", "", "", ""))
    return output.getvalue()


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace", newline="")
    parser = argparse.ArgumentParser(description="Export a performance comparison as CSV. Empty metric cells mean unreported or unavailable, not zero.")
    parser.add_argument("baseline", type=Path)
    parser.add_argument("candidate", type=Path)
    performance_compare.add_summary_selectors(parser)
    parser.add_argument("--require-matching-context", action="store_true")
    parser.add_argument("--frame-intervals-base", type=Path, help="Optional raw frame-interval file for the baseline tail and hitch rows")
    parser.add_argument("--frame-intervals-candidate", type=Path, help="Optional raw frame-interval file for the candidate tail and hitch rows")
    parser.add_argument("--spreadsheet-safe", action="store_true",
                        help="opt-in tab prefix changes text cells; spreadsheet behavior varies and save/reopen not guaranteed")
    args = parser.parse_args(argv)
    try:
        baseline = performance_compare.load_summary(args.baseline, args.baseline_trace, summary_line=args.baseline_line)
        candidate = performance_compare.load_summary(args.candidate, args.candidate_trace, summary_line=args.candidate_line)
        if (args.frame_intervals_base is None) != (args.frame_intervals_candidate is None):
            raise ValueError("--frame-intervals-base and --frame-intervals-candidate must be passed together")
        report = performance_compare.compare(baseline, candidate)
        if args.frame_intervals_base is not None:
            report["frame_intervals"] = performance_compare.compare_frame_intervals(
                performance_compare.load_frame_intervals(args.frame_intervals_base),
                performance_compare.load_frame_intervals(args.frame_intervals_candidate),
            )
        if args.require_matching_context and report["configuration_differences"]:
            raise ValueError("recorded configuration differs: " + ", ".join(report["configuration_differences"]))
        output = render_csv(report, spreadsheet_safe=args.spreadsheet_safe)
        try:
            output.encode("utf-8")
        except UnicodeEncodeError as error:
            bad = output[error.start:error.end]
            raise ValueError(f"CSV text is not valid UTF-8 at {bad!r} (a recorded name or value holds a lone surrogate); fix the source capture") from None
    except (OSError, ValueError, OverflowError, RecursionError) as error:
        parser.exit(2, f"{parser.prog}: {error}\n")
    try:
        sys.stdout.write(output)
        sys.stdout.flush()
    except OSError as error:
        if not (isinstance(error, BrokenPipeError) or (sys.platform == "win32" and error.errno == errno.EINVAL)):
            raise
        with open(os.devnull, "wb") as sink:
            os.dup2(sink.fileno(), sys.stdout.fileno())
    return 0


if __name__ == "__main__":
    sys.exit(main())
