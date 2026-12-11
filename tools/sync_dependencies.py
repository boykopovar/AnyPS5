"""Analyze a performance trace and optional simultaneous wait snapshot.

--snapshot accepts a JSON array of {thread,kind,resource,owner,ms,timed}.
Use string IDs. owner may be null. For semaphore, condition, event, equeue
or GPU waits it denotes a possible producer only. Use recursive for recursive
mutexes. Capture one blocking relationship per thread at the same instant.
--wait-log reads aggregate waits independently. --dot writes Graphviz DOT.
Recording links use batch IDs. Timestamps alone never establish ownership.
"""

import argparse
import json
import math
import re
from collections import defaultdict
from pathlib import Path

from trace_digest import load_trace


def wait_cycles(snapshot):
    waiting = {}
    for row in snapshot:
        thread = row["thread"]
        if not all(isinstance(row[k], str) and row[k] for k in ("thread", "resource", "kind")):
            raise ValueError("expected string identifiers")
        if thread in waiting or type(row["timed"]) is not bool:
            raise ValueError("expected one wait per thread and boolean timed")
        if row["owner"] is not None and (not isinstance(row["owner"], str) or not row["owner"]):
            raise ValueError("invalid owner")
        if type(row["ms"]) not in (float, int) or not math.isfinite(row["ms"]) or row["ms"] < 0:
            raise ValueError("invalid duration")
        waiting[thread] = row
    done = set()
    cycles = []
    for thread in waiting:
        path = {}
        while thread in waiting and thread not in done:
            if thread in path:
                loop = [waiting[key] for key in list(path)[path[thread]:]]
                certain = all(r["kind"] in ("mutex", "recursive", "join", "rwlock") for r in loop)
                timed = any(r["timed"] for r in loop)
                cycles.append(dict(waits=loop, ownership=certain, timed=timed,
                                   simultaneous_ms=min(r["ms"] for r in loop)))
                break
            path[thread] = len(path)
            row = waiting[thread]
            if row["kind"] == "sleep" or (row["kind"] == "recursive" and thread == row["owner"]):
                break
            thread = row["owner"]
        done.update(path)
    return cycles


def dependency_graph(trace):
    recorded = defaultdict(list)
    executed = defaultdict(list)
    for tid, start, duration, name, batch in trace.batched:
        if trace.name(tid) == "gpu":
            if name == "batch":
                executed[batch].append((tid, start, duration))
        else:
            recorded[batch].append(dict(thread=tid, name=name, start_us=start, end_us=start + duration))
    links = []
    ambiguous = []
    for batch, spans in executed.items():
        if len(spans) != 1:
            ambiguous.append(batch)
            continue
        tid, start, duration = spans[0]
        sources = recorded.get(batch, [])
        latest = max((s["end_us"] for s in sources), default=None)
        links.append(dict(batch=batch, gpu=tid, start_us=start, finish_us=start + duration, recording=sources,
                          gap_us=None if latest is None else start - latest))
    return dict(batches=links, ambiguous=ambiguous, without_gpu=[b for b in recorded if b not in executed],
                losses=trace.losses, last_present=trace.presents[-1] if trace.presents else None)


def dot(result):
    lines = ["digraph dependencies {"]
    for i, batch in enumerate(result["batches"]):
        label = "GPU batch " + str(batch["batch"]) + " at " + str(batch["start_us"]) + " us"
        lines.append(f'  b{i} [label={json.dumps(label)}];')
        for source in batch["recording"]:
            name = json.dumps("tid " + str(source["thread"]))
            lines.append(f'  {name} -> b{i} [label={json.dumps(source["name"])}];')
    for row in result["snapshot"]:
        if row["owner"] is not None and row["kind"] != "sleep":
            label = json.dumps(row["kind"] + " " + row["resource"])
            a, b = (json.dumps("tid " + row[k]) for k in ("thread", "owner"))
            style = "solid" if not row["timed"] and row["kind"] in ("mutex", "recursive", "rwlock", "join") else "dashed"
            lines.append(f"  {a} -> {b} [label={label},style={style}];")
    return "\n".join(lines + ["}"])


def hotspots(lines):
    pattern = re.compile(r" \| ([^|]+?) x(\d+) [\d.]+s \(avg [\d.]+ ms, max (\d+) ms, (\d+) timeouts, tid (\d+)\)")
    rows = [dict(site=site, calls=int(count), max_ms=int(ms), timeouts=int(timeouts), last_tid=int(tid))
            for line in lines if line.startswith("[waits]")
            for site, count, ms, timeouts, tid in pattern.findall(line)]
    return sorted(rows, key=lambda row: -row["max_ms"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    for name in ("snapshot", "dot", "wait-log"):
        parser.add_argument("--" + name, type=Path)
    args = parser.parse_args()
    try:
        result = dependency_graph(load_trace(args.trace))
        snapshot = json.loads(args.snapshot.read_text(encoding="utf-8")) if args.snapshot else []
        result.update(snapshot=snapshot, cycles=wait_cycles(snapshot))
        if args.wait_log:
            with args.wait_log.open(encoding="utf-8", errors="replace") as source:
                result["hotspots"] = hotspots(source)
        if args.dot:
            with args.dot.open("x", encoding="utf-8") as output:
                output.write(dot(result))
        print(json.dumps(result, indent=2))
    except (OSError, ValueError, TypeError, KeyError, AttributeError, OverflowError, RecursionError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
