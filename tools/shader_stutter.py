"""Compare shader work in one or two performance traces (JSON or gzip).

Example: shader_stutter.py cold.json.gz --compare warm.json.gz --budget-ms 16.667
Optionally pass --report and --compare-report with matching run reports.
--jobs reads a JSON array of {shader,queued_us,start_us,end_us,cache} from
an instrumented run on the same clock. cache is hit or miss. Standard traces
do not give shader identity. Overlap measures wall time, not causation.
"""

import argparse
import bisect
import errno
import io
import json
import math
import os
import sys
import zlib
from collections import Counter, defaultdict
from pathlib import Path

import run_report_summary
from trace_digest import frame_duration_ms, load_trace


def union_ms(spans):
    total = 0
    until = -math.inf
    for start, end in sorted(spans):
        total += max(0, end - max(until, start))
        until = max(until, end)
    return total / 1000


def category(name):
    if name.endswith((".shader_compile_and_link", ".shader_compile")):
        return "compile"
    if name in ("Vulkan.GraphicsPipeline.create", "Vulkan.GraphicsPipelineLibrary",
                "Vulkan.GraphicsPipelineLink") or name.endswith(".pipeline_create"):
        return "create"
    if name in ("Shader.PrepareArtifact", "Vulkan.GraphicsPipelinePrebuild",
                "Vulkan.GraphicsPipeline.modules_and_state", "Vulkan.ComputePipeline"):
        return "prepare"
    if "wait" in name.lower() and any(word in name.lower() for word in ("shader", "pipeline")):
        return "wait"
    return None


def analyze_stutter(trace, budget, jobs=(), report=None, *, jobs_path=None):
    if not math.isfinite(budget) or budget <= 0:
        raise ValueError("expected a positive frame budget")
    frames = trace.frames(None)
    starts = [row[1] for row in frames]
    activity = defaultdict(lambda: defaultdict(list))
    durations = [frame_duration_ms(left, right) for _, left, right, _ in frames]
    identities = defaultdict(list)

    def record(start, end, kind, shader=None):
        for i in range(max(0, bisect.bisect_right(starts, start) - 1), len(frames)):
            _, left, right, _ = frames[i]
            if left >= end:
                break
            begin, finish = max(start, left), min(end, right)
            if begin < finish:
                spans = activity[i]
                if durations[i] <= budget:
                    continue
                spans[kind].append((begin, finish))
                if shader is not None:
                    identities[i].append(shader)

    categories = {}
    for tid, slices in trace.slices.items():
        if trace.name(tid) == "gpu":
            continue
        for ts, dur, name, *_ in slices:
            if name not in categories:
                categories[name] = category(name)
            kind = categories[name]
            if kind:
                record(ts, ts + dur, kind)
    misses = Counter()
    queue = []
    hits = 0
    longest = {}
    for index, job in enumerate(jobs, 1):
        if not isinstance(job, dict):
            raise ValueError(f"{jobs_path or 'jobs'}: job {index}: expected an object")
        for field in ("shader", "queued_us", "start_us", "end_us", "cache"):
            if field not in job:
                raise ValueError(f"{jobs_path or 'jobs'}: job {index}: missing {field}")
        key = job["shader"]
        q, start, end = (job[k] for k in ("queued_us", "start_us", "end_us"))
        if (not isinstance(key, str) or not key or job["cache"] not in ("hit", "miss")
                or not all(type(x) in (int, float) and math.isfinite(x) for x in (q, start, end))
                or not q <= start <= end):
            raise ValueError(f"{jobs_path or 'jobs'}: job {index}: invalid shader job")
        if job["cache"] == "hit":
            hits += 1
            continue
        queue.extend([(q, 1), (start, -1)])
        misses[key] += 1
        longest[key] = max(longest.get(key, 0), (end - start) / 1000)
        record(start, end, "job", key)
    depth = peak = 0
    for _, delta in sorted(queue):
        depth += delta
        peak = max(peak, depth)
    slow = []
    for i, _, _, present in frames:
        if durations[i] <= budget:
            continue
        spans = activity.get(i, {})
        slow.append(dict(present=present, frame_ms=durations[i],
                         overlap_ms=union_ms([pair for values in spans.values() for pair in values]),
                         by_phase_ms={k: union_ms(v) for k, v in spans.items()},
                         shader_misses=Counter(identities[i])))
    result = dict(frames=len(frames), slow=slow, losses=trace.losses, frames_with_activity=len(activity),
                  slow_overlap_ms=sum(row["overlap_ms"] for row in slow))
    if jobs:
        result.update(hit_rate=hits / len(jobs), peak_queued=peak, longest_ms=longest,
                      repeated_misses={k: n for k, n in misses.items() if n > 1})
    if report is not None:
        run_report_summary.validate_report(report)
        if report["coverage"]["shaders"]:
            result["run_shaders"] = {k: report["shaders"].get(k) for k in ("compiled", "failed", "cacheHits")}
    return result


def read_report(path):
    try:
        return run_report_summary.read_report(path)
    except ValueError as error:
        raise ValueError(f"{path}: {error}") from error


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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--budget-ms", type=float, default=1000 / 60)
    for key in ("compare", "jobs", "report", "compare-report", "compare-jobs"):
        parser.add_argument("--" + key, type=Path)
    args = parser.parse_args()

    def analyze(path, jobs, report):
        records = read_report(jobs) if jobs else []
        if not isinstance(records, list):
            raise ValueError(f"{jobs}: expected a JSON array of jobs")
        try:
            trace = load_trace(path, include_batches=False)
        except zlib.error as error:
            raise ValueError(f"{path}: invalid gzip data: {error}") from error
        return analyze_stutter(trace, args.budget_ms, records,
                               read_report(report) if report else None, jobs_path=jobs)

    try:
        result = {"first": analyze(args.trace, args.jobs, args.report)}
        if args.compare:
            result["second"] = analyze(args.compare, args.compare_jobs, args.compare_report)
            for side, path in (("first", args.trace), ("second", args.compare)):
                if not result[side]["frames"]:
                    parser.error(f"{path} ({side} trace) has no complete frames; comparison deltas are not meaningful")
            result["slow_count_delta"] = len(result["second"]["slow"]) - len(result["first"]["slow"])
            result["overlap_delta_ms"] = result["second"]["slow_overlap_ms"] - result["first"]["slow_overlap_ms"]
        elif args.compare_jobs or args.compare_report:
            parser.error("comparison inputs require --compare")
        write_stdout(json.dumps(result, indent=2) + "\n")
    except (EOFError, OSError, ValueError, TypeError, KeyError, AttributeError, OverflowError, RecursionError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
