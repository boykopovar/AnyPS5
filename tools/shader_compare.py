import argparse
import array
import collections
import concurrent.futures
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path


REPLAY = Path("core/libs/prx/libSceAgcDriver/agc_shader_replay")
RUNTIME_LIBRARIES = Path("core/libs/libs/unpatched")
BATCH_REQUESTS = 64
LISTED = 10
SPIRV_HEADER_WORDS = 5
REQUEST_LINE = re.compile(r"^(\d+)\.req: (?:could not load request: (.*))?")
FAILURE_LINE = re.compile(r"^  [a-z ]+ failed(?: after the retry)?: (.*)")
WRITE_FAILURE = re.compile(r"^  (could not write .*)", re.MULTILINE)
VARYING = re.compile(r"0x[0-9a-fA-F]+|\d+")
IDENTICAL = "identical"
SAME_OPERATIONS = "changed, same operations"
CHANGED = "changed, other operations"
NEWLY_FAILING = "newly failing"
NEWLY_TRANSLATING = "newly translating"
FAILING_ALIKE = "failing in both, same message"
FAILING_OTHERWISE = "failing in both, other message"
STATUSES = (IDENTICAL, SAME_OPERATIONS, CHANGED, NEWLY_TRANSLATING, FAILING_ALIKE, FAILING_OTHERWISE, NEWLY_FAILING)


def replay_program(build):
    program = build / REPLAY
    for path in (build, program, program.with_suffix(".exe")):
        if path.is_file():
            return [str(path.resolve())]
    raise ValueError(f"{program} is missing: build the target agc_shader_replay")


def environment(build):
    libraries = str((build / RUNTIME_LIBRARIES).resolve())
    return dict(os.environ, ANYPS5_NO_SHADER_CACHE="1", PATH=libraries + os.pathsep + os.environ.get("PATH", ""))


def only_prepared(request):
    return request.name.endswith(".prepare.req")


def failure_messages(output):
    messages, request = {}, None
    for line in output.splitlines():
        if match := REQUEST_LINE.match(line):
            request = int(match[1])
            if match[2] is not None:
                messages[request] = match[2]
        elif match := FAILURE_LINE.match(line):
            messages[request] = match[1]
    return messages


def replay(build, requests, options, timeout):
    with tempfile.TemporaryDirectory(prefix="shader_compare_") as folder:
        names = [f"{index}.req" for index in range(len(requests))]
        for request, name in zip(requests, names):
            shutil.copyfile(request, Path(folder, name))
        started = time.perf_counter()
        try:
            done = subprocess.run([*replay_program(build), "--spv", *options, *names], cwd=folder, env=environment(build),
                                  stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=timeout)
            stopped = None if done.returncode in (0, 1) else f"the replay crashed with exit code {done.returncode}"
        except subprocess.TimeoutExpired:
            stopped = f"no result within {timeout} s"
        seconds = time.perf_counter() - started
        if stopped is None:
            output = done.stdout.decode("utf-8", "replace")
            if unwritten := WRITE_FAILURE.search(output):
                raise ValueError(f"the replay of {build} {unwritten[1].rstrip()}")
            messages = failure_messages(output)
            modules = [Path(folder, name + ".spv") for name in names]
            return [module.read_bytes() if module.is_file() else messages.get(index, "neither a module nor a message")
                    for index, module in enumerate(modules)], seconds
    if len(requests) == 1:
        return [stopped], None
    return [replay(build, [request], options, timeout)[0][0] for request in requests], None


def operations(module):
    words = array.array("I", module)
    counts, position = collections.Counter(), SPIRV_HEADER_WORDS
    while position < len(words):
        length = words[position] >> 16
        if length == 0:
            raise ValueError("a module holds an instruction without a length")
        counts[words[position] & 0xffff] += 1
        position += length
    return counts


def message_kind(message):
    return VARYING.sub("#", message)


def outcome(request, before, after):
    result = {"request": str(request)}
    failed = isinstance(before, str), isinstance(after, str)
    if all(failed):
        alike = message_kind(before) == message_kind(after)
        result["status"] = FAILING_ALIKE if alike else FAILING_OTHERWISE
        result["message"] = after if alike else f"{before} -> {after}"
        return result
    if any(failed):
        result["status"] = NEWLY_FAILING if failed[1] else NEWLY_TRANSLATING
        result["message"] = after if failed[1] else before
        return result
    if before == after:
        result["status"] = IDENTICAL
    else:
        result["status"] = SAME_OPERATIONS if operations(before) == operations(after) else CHANGED
    result["words"] = [len(before) // 4, len(after) // 4]
    return result


def compare(baseline, candidate, requests, options, jobs, timeout, runs=1):
    groups = collections.defaultdict(list)
    for request in requests:
        groups[only_prepared(request)].append(request)
    batches = [(group[start:start + BATCH_REQUESTS], [*options, "--prepare"] if prepare else options)
               for prepare, group in groups.items() for start in range(0, len(group), BATCH_REQUESTS)]

    def run(task):
        repetition, index = task
        paths, arguments = batches[index]
        sides = [None, None]
        for side in (0, 1) if (repetition + index) % 2 == 0 else (1, 0):
            sides[side] = replay((baseline, candidate)[side], paths, arguments, timeout)
        (before, first), (after, second) = sides
        return index, (first, second), [outcome(*entry) for entry in zip(paths, before, after)]

    found, times = collections.defaultdict(list), collections.defaultdict(list)
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        for index, seconds, outcomes in pool.map(run, [(repetition, index) for repetition in range(runs) for index in range(len(batches))]):
            for result in outcomes:
                found[result["request"]].append(result)
            if None not in seconds:
                times[index].append(seconds)
    results = [max(repeated, key=lambda result: (result["status"] != FAILING_ALIKE, STATUSES.index(result["status"]))) for repeated in found.values()]
    return results, {"seconds": [sum(min(seconds[side] for seconds in batch) for batch in times.values()) for side in (0, 1)],
                     "timed_requests": sum(len(batches[index][0]) for index in times)}


def find_requests(paths):
    found = {}
    for path in paths:
        for file in sorted(path.rglob("*.req")) if path.is_dir() else [path]:
            below = file.relative_to(path).parts if path.is_dir() else ()
            folder = below[0] if len(paths) == 1 and len(below) > 1 else str(path if below else file.parent)
            _, folders = found.setdefault((only_prepared(file), hashlib.sha256(file.read_bytes()).digest()), (file, []))
            if folder not in folders:
                folders.append(folder)
    return dict(found.values())


def check_baseline(baseline, requests, options, jobs, timeout):
    sample = requests[::-(-len(requests) // BATCH_REQUESTS)]
    results, _ = compare(baseline, baseline, sample, options, jobs, timeout)
    unstable = [result["request"] for result in results if result["status"] not in (IDENTICAL, FAILING_ALIKE)]
    if unstable:
        raise ValueError(f"the baseline differs from itself for {unstable[0]}")
    if all(result["status"] == FAILING_ALIKE for result in results):
        raise ValueError(f"the baseline translates none of {len(sample)} requests: {results[0]['message']}")


def failure_lines(results, listed):
    groups = collections.defaultdict(list)
    for result in results:
        groups[message_kind(result["message"])].append(result)
    for group in sorted(groups.values(), key=len, reverse=True):
        yield f"  {len(group)}: {group[0]['message']}"
        yield from (f"    {result['request']}" for result in group[:listed])


def folder_lines(results):
    counts = collections.defaultdict(collections.Counter)
    for result in results:
        for folder in result["folders"]:
            counts[folder][result["status"]] += 1
    if len(counts) > 1:
        yield from ("", "By folder:")
        for folder, statuses in sorted(counts.items()):
            yield f"  {folder}: {sum(statuses.values())} requests; " + "; ".join(f"{status}: {statuses[status]}" for status in STATUSES if statuses[status])


def report(results):
    found = {status: [result for result in results if result["status"] == status] for status in STATUSES}
    lines = [*(f"{status}: {len(found[status])}" for status in STATUSES), *folder_lines(results)]
    changed = [*found[SAME_OPERATIONS], *found[CHANGED]]
    if changed:
        before, after = (sum(result["words"][side] for result in changed) for side in (0, 1))
        growth = {result["request"]: result["words"][1] - result["words"][0] for result in changed}
        larger, smaller = sum(value > 0 for value in growth.values()), sum(value < 0 for value in growth.values())
        lines += ["", f"Changed modules: {before} -> {after} SPIR-V words, {larger} larger, {smaller} smaller. The largest differences:"]
        for result in sorted(changed, key=lambda result: -abs(growth[result["request"]]))[:LISTED]:
            lines.append(f"  {growth[result['request']]:+d} words ({result['words'][0]} -> {result['words'][1]}): {result['request']}")
    for status in (FAILING_ALIKE, FAILING_OTHERWISE, NEWLY_TRANSLATING, NEWLY_FAILING):
        if found[status]:
            lines += ["", f"{status.capitalize()}, by message:", *failure_lines(found[status], 1 if status == FAILING_ALIKE else LISTED)]
    return "\n".join(lines)


def positive(text):
    value = int(text)
    if value < 1:
        raise argparse.ArgumentTypeError("must be at least 1")
    return value


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="Replay captured shader requests with two builds and compare the SPIR-V. Exit code 0: nothing newly "
                                     "fails, 1: a request newly fails, 2: the comparison could not be made.")
    parser.add_argument("requests", type=Path, nargs="+", help=".req files, or folders searched for them; equal files count once")
    parser.add_argument("--baseline", type=Path, required=True, help="build folder of the base commit, or its agc_shader_replay")
    parser.add_argument("--candidate", type=Path, required=True, help="build folder of the change, or its agc_shader_replay")
    parser.add_argument("--replay-arg", action="append", default=[], metavar="ARG", help="option for both replays, such as --replay-arg=--robust2")
    parser.add_argument("--expect-identical", action="store_true", help="exit with 1 for every difference, for a change that must keep the modules")
    parser.add_argument("--every", type=positive, default=1, metavar="N", help="replay every Nth request")
    parser.add_argument("--jobs", type=positive, default=os.cpu_count() or 1, help="replays at the same time")
    parser.add_argument("--timeout", type=positive, default=300, help="seconds for one replay of up to 64 requests")
    parser.add_argument("--runs", type=positive, default=1, metavar="N", help="replay everything N times and add up each batch's fastest time; --jobs 1 keeps other replays out of it")
    parser.add_argument("--json", type=Path, metavar="FILE", help="write every result to a file")
    args = parser.parse_args(argv)
    started = time.monotonic()
    try:
        folders = find_requests(args.requests)
        requests = list(folders)[::args.every]
        if not requests:
            raise ValueError("no .req file found")
        check_baseline(args.baseline, requests, args.replay_arg, args.jobs, args.timeout)
        results, timing = compare(args.baseline, args.candidate, requests, args.replay_arg, args.jobs, args.timeout, args.runs)
        for result in results:
            result["folders"] = folders[Path(result["request"])]
        if args.json:
            args.json.write_text(json.dumps({"runs": args.runs, **timing, "requests": results}, indent=1) + "\n", encoding="utf-8")
    except (OSError, ValueError) as error:
        parser.exit(2, f"{parser.prog}: {error}\n")
    print(f"{len(requests)} requests in {time.monotonic() - started:.0f} s\n{report(results)}")
    seconds, timed = timing["seconds"], timing["timed_requests"]
    if timed:
        scope = "" if timed == len(requests) else f" of {timed} of the {len(requests)} requests"
        print(f"\nReplay time{scope}, sum of each batch's fastest of {args.runs}: {seconds[0]:.2f} s -> {seconds[1]:.2f} s ({100 * (seconds[1] / seconds[0] - 1):+.1f} %)")
    allowed = {IDENTICAL, FAILING_ALIKE} if args.expect_identical else set(STATUSES) - {NEWLY_FAILING}
    return int(any(result["status"] not in allowed for result in results))


if __name__ == "__main__":
    sys.exit(main())
