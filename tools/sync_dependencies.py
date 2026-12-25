"""Analyze a performance trace and optional simultaneous wait snapshot.

--snapshot accepts a JSON array of {thread,kind,resource,owner,ms,timed}.
Use string IDs. owner may be null. For semaphore, condition, event, equeue
or GPU waits it denotes a possible producer only. Use recursive for recursive
mutexes. Capture one blocking relationship per thread at the same instant.
--wait-log reads aggregate waits independently. --dot writes Graphviz DOT.
--operations accepts JSON rows in an array with name, lane, start_us,
end_us and optional signals and waits arrays. Each synchronization token
must identify one generation (e.g. fence:7:4). Signals occur at completion
and waits before start. The longest linked path sums operation durations.
Only explicit links count. Missing producers remain external.
Recording links use batch IDs. Timestamps alone never establish ownership.
"""

import argparse
import errno
import io
import json
import math
import os
import re
import sys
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


def linked_operations(rows):
    producers = {}
    for index, row in enumerate(rows):
        if not all(isinstance(row[k], str) and row[k] for k in ("lane", "name")):
            raise ValueError("invalid operation label")
        if not all(type(row[k]) in (int, float) and math.isfinite(row[k]) for k in ("start_us", "end_us")):
            raise ValueError("invalid operation time")
        if row["end_us"] <= row["start_us"]:
            raise ValueError("expected positive operation duration")
        for field in ("signals", "waits"):
            tokens = row.get(field, [])
            if not isinstance(tokens, list) or not all(isinstance(t, str) and t for t in tokens):
                raise ValueError("invalid synchronization tokens")
        for token in row.get("signals", []):
            if token in producers:
                raise ValueError("ambiguous signal generation")
            producers[token] = index
    costs = {}
    previous = {}
    links = []
    external = []
    for index in sorted(range(len(rows)), key=lambda i: rows[i]["start_us"]):
        row = rows[index]
        costs[index] = row["end_us"] - row["start_us"]
        for token in row.get("waits", []):
            if token not in producers:
                external.append(dict(waiter=index, token=token))
                continue
            source = producers[token]
            gap = row["start_us"] - rows[source]["end_us"]
            if gap < 0:
                raise ValueError("wait precedes producer completion")
            links.append(dict(source=source, target=index, token=token, gap_us=gap))
            if index not in previous or costs[source] > costs[previous[index]]:
                previous[index] = source
        if index in previous:
            costs[index] += costs[previous[index]]
    path = []
    if costs:
        current = max(costs, key=costs.get)
        while current is not None:
            path.append(current)
            current = previous.get(current)
    return dict(operations=rows, links=links, external=external, critical_path=path[::-1],
                path_work_us=max(costs.values(), default=0))


def dot(result):
    lines = ["digraph dependencies {"]
    graph = result.get("synchronization", {})
    path = set(graph.get("critical_path", []))
    for i, operation in enumerate(graph.get("operations", [])):
        label = json.dumps(operation["lane"] + " " + operation["name"], ensure_ascii=False)
        colour = "red" if i in path else "black"
        lines.append(f"  op{i} [label={label},color={colour}];")
    for edge in graph.get("links", []):
        lines.append(f'  op{edge["source"]} -> op{edge["target"]} [label={json.dumps(edge["token"], ensure_ascii=False)}];')
    for i, batch in enumerate(result["batches"]):
        label = "GPU batch " + str(batch["batch"]) + " at " + str(batch["start_us"]) + " us"
        lines.append(f'  b{i} [label={json.dumps(label, ensure_ascii=False)}];')
        for source in batch["recording"]:
            name = json.dumps("tid " + str(source["thread"]), ensure_ascii=False)
            lines.append(f'  {name} -> b{i} [label={json.dumps(source["name"], ensure_ascii=False)}];')
    for row in result["snapshot"]:
        if row["kind"] == "recursive" and row["thread"] == row["owner"]:
            continue
        if row["owner"] is not None and row["kind"] != "sleep":
            label = json.dumps(row["kind"] + " " + row["resource"], ensure_ascii=False)
            a, b = (json.dumps("tid " + row[k], ensure_ascii=False) for k in ("thread", "owner"))
            style = "solid" if not row["timed"] and row["kind"] in ("mutex", "recursive", "rwlock", "join") else "dashed"
            lines.append(f"  {a} -> {b} [label={label},style={style}];")
    return "\n".join(lines + ["}"])


def hotspots(lines):
    pattern = re.compile(r" \| ([^|]+?) x(\d+) [\d.]+s \(avg [\d.]+ ms, max (\d+) ms, (\d+) timeouts, tid (\d+)\)")
    rows = [dict(site=site, calls=int(count), max_ms=int(ms), timeouts=int(timeouts), last_tid=int(tid))
            for line in lines if line.startswith("[waits]")
            for site, count, ms, timeouts, tid in pattern.findall(line)]
    return sorted(rows, key=lambda row: -row["max_ms"])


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
    for name in ("snapshot", "dot", "wait-log", "operations"):
        parser.add_argument("--" + name, type=Path)
    args = parser.parse_args()
    try:
        result = dependency_graph(load_trace(args.trace))
        snapshot = json.loads(args.snapshot.read_text(encoding="utf-8")) if args.snapshot else []
        result.update(snapshot=snapshot, cycles=wait_cycles(snapshot))
        if args.operations:
            operations = json.loads(args.operations.read_text(encoding="utf-8"))
            result["synchronization"] = linked_operations(operations)
        if args.wait_log:
            with args.wait_log.open(encoding="utf-8", errors="replace") as source:
                result["hotspots"] = hotspots(source)
        if args.dot:
            with args.dot.open("x", encoding="utf-8") as output:
                output.write(dot(result))
        write_stdout(json.dumps(result, indent=2) + "\n")
    except (OSError, ValueError, TypeError, KeyError, AttributeError, OverflowError, RecursionError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
