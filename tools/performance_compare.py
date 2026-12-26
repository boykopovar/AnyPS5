import argparse
import errno
import io
import json
import math
import os
import re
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
    for field in ("graphics_track", "owned_draw_counts"):
        counters = summary.get(field, {})
        if not isinstance(counters, dict) or any(not isinstance(name, str) for name in counters):
            raise ValueError(f"{field} must map names to unsigned 64-bit integers")
        for name, value in counters.items():
            unsigned_count(value, f"{field}.{name}")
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
    ranked = summary["top_phases_ms_per_frame"]
    if name in ranked:
        return ranked[name]
    total = summary.get("phase_totals_ms", {}).get(name)
    return total / summary["presents"] if total is not None else None


def compare(baseline, candidate):
    metrics = {f"frame_ms.{key}": delta(baseline["frame_ms"][key], candidate["frame_ms"][key])
               for key in PERCENTILES}
    metrics["mean_frame_ms"] = delta(baseline["window"]["ms"] / baseline["presents"],
                                      candidate["window"]["ms"] / candidate["presents"])
    metrics["gpu_busy_ms_per_present"] = delta(baseline["gpu_busy_ms_per_present"], candidate["gpu_busy_ms_per_present"])
    before_phases = baseline["top_phases_ms_per_frame"]
    after_phases = candidate["top_phases_ms_per_frame"]
    phases = {name: delta(phase_per_present(baseline, name), phase_per_present(candidate, name))
              for name in sorted(before_phases.keys() | after_phases.keys())}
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
             "Phases outside a capture's top list use its recorded total divided by presents when available.",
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
        unbound = summary.get("owned_draw_counts", {}).get("OwnedDraw.unbound", 0)
        if unbound:
            notes.append(f"{label}: {unbound} unbound draw counts could not be attributed.")
        if summary["trace_dropped"] and ((not threads and not unbound) or any(thread.get("events_lost", 0) for thread in threads.values())):
            if totals_full:
                notes.append(f"{label}: trace events were dropped; the event trace is incomplete.")
            else:
                notes.append(f"{label}: trace events were dropped; the event trace omits some of the work included in phase totals.")
        if summary["dirty"] is not False:
            notes.append(f"{label}: source tree is dirty or its state is unknown; the commit alone does not identify the build.")
        missing = [key for key in (*CONTEXT, *OPTIONAL_STRINGS, *OPTIONAL_INTEGERS) if not summary.get(key)]
        if missing:
            notes.append(f"{label}: missing configuration: {', '.join(missing)}.")
    return {"baseline": baseline, "candidate": candidate, "configuration_differences": differences,
            "metrics_ms": metrics, "top_phases_ms_per_frame": phases, "worker_busy_pct": workers,
            "graphics_track": graphics, "notes": notes}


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


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="Compare two aps5-summary.jsonl captures. "
                                     "Reports numerical differences, not statistical significance or an automatic pass/fail verdict.")
    parser.add_argument("baseline", type=Path, help="Baseline summary JSONL file")
    parser.add_argument("candidate", type=Path, help="Candidate summary JSONL file")
    parser.add_argument("--require-matching-context", action="store_true",
                        help="reject differences in recorded configuration, including optional machine/title metadata; scene identity is not checked")
    add_summary_selectors(parser)
    parser.add_argument("--json", action="store_true", help="Write JSON instead of Markdown")
    args = parser.parse_args(argv)
    try:
        baseline = load_summary(args.baseline, args.baseline_trace, summary_line=args.baseline_line)
        candidate = load_summary(args.candidate, args.candidate_trace, summary_line=args.candidate_line)
        report = compare(baseline, candidate)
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


if __name__ == "__main__":
    main()
