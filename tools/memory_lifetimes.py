"""Compare live ranges in a memory trace at two inclusive line numbers.

Use --start N and --end M to restrict the comparison. Optional --resources
accepts JSON lines with line, action (create/release), domain (cpu/gpu),
kind, id and, for creation, bytes and site. Each domain is independent.
Guest mappings are virtual ranges, not additional physical allocations.
Unmatched releases may predate capture. Growth alone cannot prove a leak.
"""

import argparse
import json
from bisect import bisect_left
from collections import Counter, defaultdict
from pathlib import Path

from memory_trace_address import decode_trace, iter_events


def analyze_lifetimes(events, resources=(), start=0, end=None):
    if start < 0 or (end is not None and end < start):
        raise ValueError("invalid line interval")
    live = {}
    ranges = []
    counts = defaultdict(Counter)
    warnings = []
    peak = Counter()
    current = Counter()
    before = Counter()
    samples = defaultdict(list)
    rising_groups = set()

    def change(group, amount, line):
        current[group] += amount
        if line <= start:
            before[group] += amount
            peak[group] = current[group]
        else:
            peak[group] = max(peak[group], current[group])
            if not samples[group]:
                rising_groups.add(group)
            elif current[group] <= samples[group][-1]:
                rising_groups.discard(group)
            samples[group] = (samples[group] + [current[group]])[-3:]

    for event in events:
        if end is not None and event.line > end:
            break
        op = event.operation
        if not event.size or (op != "reserve" and not op.startswith(("map ", "unmap", "remap "))):
            continue
        lo, hi = event.address, event.address + event.size
        first = bisect_left(ranges, (lo,))
        if first and ranges[first - 1][1] > lo:
            first -= 1
        stop = bisect_left(ranges, (hi,), first)
        kept = []
        covered = 0
        for a, b, site, born in ranges[first:stop]:
            if op.startswith("map ") and site != "reserve":
                warnings.append(dict(line=event.line, issue="overlapping map", previous=born))
            covered += min(b, hi) - max(a, lo)
            if a < lo:
                kept.append((a, lo, site, born))
            if hi < b:
                kept.append((hi, b, site, born))
        if op.startswith("unmap"):
            if covered < event.size:
                warnings.append(dict(line=event.line, issue="untracked unmap", bytes=event.size - covered))
            counts["guest"]["unmaps"] += 1
            change("guest", -covered, event.line)
        else:
            kept.append((lo, hi, op, event.line))
            counts["guest"]["maps"] += 1
            change("guest", event.size - covered, event.line)
        ranges[first:stop] = sorted(kept)

    last = 0
    for item in resources:
        line = item["line"]
        if type(line) is not int or line < max(last, 1):
            raise ValueError("resource lines must be positive and ordered")
        last = line
        if end is not None and line > end:
            break
        if item["domain"] not in ("cpu", "gpu") or not all(
                isinstance(item[k], str) and item[k] for k in ("kind", "id")):
            raise ValueError("expected cpu/gpu domain and string kind and id")
        group = item["domain"] + "/" + item["kind"]
        key = group, item["id"]
        if item["action"] == "create":
            size = item["bytes"]
            if type(size) is not int or size < 0 or not isinstance(item["site"], str):
                raise ValueError("invalid creation size or site")
            if key in live:
                warnings.append(dict(line=line, issue="duplicate creation", group=group, previous=live[key]["line"]))
                continue
            live[key] = item
            counts[group]["created"] += 1
            change(group, size, line)
        elif item["action"] == "release":
            old = live.pop(key, None)
            if old is None:
                warnings.append(dict(line=line, issue="unmatched release", group=group))
                continue
            counts[group]["released"] += 1
            change(group, -old["bytes"], line)
        else:
            raise ValueError("unknown resource action")

    sites = defaultdict(Counter)
    for a, b, site, born in ranges:
        sites["guest"][site] += b - a
    for (group, _), item in live.items():
        sites[group][item["site"]] += item["bytes"]
    results = {}
    for group in counts:
        history = samples[group]
        rising = len(history) >= 3 and group in rising_groups
        results[group] = dict(counts[group], start_bytes=before[group], end_bytes=current[group],
                              delta_bytes=current[group] - before[group], peak_bytes=peak[group],
                              sustained_growth=rising and current[group] > before[group],
                              live_bytes_by_site=sites[group].most_common())
    return dict(groups=results, warnings=warnings, live_ranges=ranges,
                outstanding=[dict(group=g, id=i, created=v["line"], bytes=v["bytes"], site=v["site"])
                             for (g, i), v in live.items()])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--start", type=int, default=0)
    parser.add_argument("--end", type=int)
    parser.add_argument("--resources", type=Path)
    args = parser.parse_args()
    try:
        with args.log.open("rb") as source:
            resources = args.resources.read_text(encoding="utf-8").splitlines() if args.resources else []
            result = analyze_lifetimes(iter_events(decode_trace(source)), map(json.loads, resources),
                                       args.start, args.end)
        print(json.dumps(result, indent=2))
    except (OSError, ValueError, TypeError, KeyError, AttributeError, OverflowError, RecursionError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
