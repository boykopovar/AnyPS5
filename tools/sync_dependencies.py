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
import zlib

from ab_split import open_log
from performance_compare import unique_json_object
from trace_digest import load_trace

MAX_JSON_BYTES = 32 * 1024 * 1024


def _reject_constant(value):
    raise ValueError(f"non-finite JSON constant: {value}")


def _load_json_array(path, label):
    with path.open("rb") as source:
        raw = source.read(MAX_JSON_BYTES + 1)
    if len(raw) > MAX_JSON_BYTES:
        raise ValueError(f"{path}: {label} exceeds {MAX_JSON_BYTES}-byte limit")
    try:
        data = json.loads(raw.decode("utf-8-sig"), object_pairs_hook=unique_json_object,
                          parse_constant=_reject_constant)
    except ValueError as error:
        raise ValueError(f"{path}: {error}") from error
    if not isinstance(data, list):
        raise ValueError(f"{path}: expected a JSON array for {label}")
    return data


def _batch_key(batch):
    return isinstance(batch, str), batch


def wait_cycles(snapshot):
    if not isinstance(snapshot, list):
        raise ValueError("expected a list of wait entries")
    waiting = {}
    for row in snapshot:
        if not isinstance(row, dict):
            raise ValueError("expected wait object")
        for key in ("thread", "resource", "kind", "owner", "ms", "timed"):
            if key not in row:
                raise ValueError(f"missing wait field: {key}")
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
    for thread in sorted(waiting):
        path = {}
        while thread in waiting and thread not in done:
            if thread in path:
                loop = [waiting[key] for key in list(path)[path[thread]:]]
                pivot = min(range(len(loop)), key=lambda i: loop[i]["thread"])
                loop = loop[pivot:] + loop[:pivot]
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
    cycles.sort(key=lambda cycle: [row["thread"] for row in cycle["waits"]])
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
    for batch in sorted(executed, key=_batch_key):
        spans = executed[batch]
        if len(spans) != 1:
            ambiguous.append(batch)
            continue
        tid, start, duration = spans[0]
        sources = sorted(recorded.get(batch, []),
                         key=lambda s: (s["start_us"], s["end_us"], s["thread"], s["name"]))
        latest = max((s["end_us"] for s in sources), default=None)
        links.append(dict(batch=batch, gpu=tid, start_us=start, finish_us=start + duration, recording=sources,
                          gap_us=None if latest is None else start - latest))
    links.sort(key=lambda item: (item["start_us"], item["finish_us"], _batch_key(item["batch"]), item["gpu"]))
    return dict(batches=links, ambiguous=ambiguous,
                without_gpu=sorted((b for b in recorded if b not in executed), key=_batch_key),
                losses=sorted(trace.losses, key=lambda entry: (entry[1], entry[0], entry[2])),
                last_present=trace.presents[-1] if trace.presents else None)


def linked_operations(rows):
    if not isinstance(rows, list):
        raise ValueError("expected a list of operations")
    producers = {}
    for index, row in enumerate(rows):
        if not isinstance(row, dict):
            raise ValueError("expected operation object")
        if not all(isinstance(row.get(k), str) and row[k] for k in ("lane", "name")):
            raise ValueError("invalid operation label")
        if not all(type(row.get(k)) in (int, float) and math.isfinite(row[k]) for k in ("start_us", "end_us")):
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
    for index in sorted(range(len(rows)), key=lambda i: (rows[i]["start_us"], i)):
        row = rows[index]
        costs[index] = row["end_us"] - row["start_us"]
        if not math.isfinite(costs[index]):
            raise ValueError(f"operation {index} has a nonfinite duration")
        for token in dict.fromkeys(row.get("waits", [])):
            if token not in producers:
                external.append(dict(waiter=index, token=token))
                continue
            source = producers[token]
            producer_end = rows[source]["end_us"]
            if row["start_us"] < producer_end:
                raise ValueError("wait precedes producer completion")
            gap = row["start_us"] - producer_end
            if not math.isfinite(gap):
                raise ValueError(f"operation {index} has a nonfinite synchronization gap")
            links.append(dict(source=source, target=index, token=token, gap_us=gap))
            if (index not in previous or costs[source] > costs[previous[index]] or
                    (costs[source] == costs[previous[index]] and source < previous[index])):
                previous[index] = source
        if index in previous:
            costs[index] += costs[previous[index]]
            if not math.isfinite(costs[index]):
                raise ValueError(f"operation {index} has a nonfinite accumulated cost")
    path = []
    if costs:
        current = max(costs, key=lambda i: (costs[i], -i))
        while current is not None:
            path.append(current)
            current = previous.get(current)
    path.reverse()
    if path:
        path_elapsed = rows[path[-1]]["end_us"] - rows[path[0]]["start_us"]
        path_gap = sum(rows[target]["start_us"] - rows[source]["end_us"]
                       for source, target in zip(path, path[1:]))
        if not math.isfinite(path_elapsed):
            raise ValueError("critical path has a nonfinite elapsed span")
        if not math.isfinite(path_gap):
            raise ValueError("critical path has a nonfinite accumulated gap")
    else:
        path_elapsed = 0
        path_gap = 0
    return dict(operations=rows, links=links, external=external, critical_path=path,
                path_work_us=max(costs.values(), default=0), path_elapsed_us=path_elapsed,
                path_gap_us=path_gap)


def dot(result):
    lines = ["digraph dependencies {"]
    graph = result.get("synchronization", {})
    path = set(graph.get("critical_path", []))
    cycle_waits = {
        (row["thread"], row["owner"]): cycle["simultaneous_ms"]
        for cycle in result.get("cycles", [])
        for row in cycle["waits"]
    }
    for i, operation in enumerate(graph.get("operations", [])):
        label = json.dumps(operation["lane"] + " " + operation["name"], ensure_ascii=False)
        colour = "red" if i in path else "black"
        lines.append(f"  op{i} [label={label},color={colour}];")
    for edge in graph.get("links", []):
        lines.append(f'  op{edge["source"]} -> op{edge["target"]} [label={json.dumps(edge["token"], ensure_ascii=False)}];')
    external_nodes = {}
    for edge in graph.get("external", []):
        token = edge["token"]
        if token not in external_nodes:
            node = f"ext{len(external_nodes)}"
            external_nodes[token] = node
            label = json.dumps("external " + token, ensure_ascii=False)
            lines.append(f"  {node} [label={label},shape=box,style=dashed];")
        lines.append(f'  {external_nodes[token]} -> op{edge["waiter"]} [style=dashed];')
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
            cycle_ms = cycle_waits.get((row["thread"], row["owner"]))
            text = row["kind"] + " " + row["resource"]
            if cycle_ms is not None:
                text += f" (cycle min {cycle_ms:g} ms)"
            label = json.dumps(text, ensure_ascii=False)
            a, b = (json.dumps("tid " + row[k], ensure_ascii=False) for k in ("thread", "owner"))
            style = "solid" if not row["timed"] and row["kind"] in ("mutex", "recursive", "rwlock", "join") else "dashed"
            attributes = f"label={label},style={style}"
            if cycle_ms is not None:
                attributes += ",color=red,penwidth=2"
            lines.append(f"  {a} -> {b} [{attributes}];")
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
        try:
            trace = load_trace(args.trace)
        except (EOFError, zlib.error) as error:
            raise ValueError(f"{args.trace}: invalid gzip data: {error}") from error
        result = dependency_graph(trace)
        snapshot = _load_json_array(args.snapshot, "snapshot") if args.snapshot else []
        result.update(snapshot=snapshot, cycles=wait_cycles(snapshot))
        if args.operations:
            operations = _load_json_array(args.operations, "operations")
            result["synchronization"] = linked_operations(operations)
        if args.wait_log:
            with open_log(args.wait_log) as source:
                result["hotspots"] = hotspots(source)
        serialized = json.dumps(result, indent=2, allow_nan=False) + "\n"
        if args.dot:
            try:
                dot_bytes = dot(result).encode("utf-8")
            except UnicodeEncodeError as error:
                raise ValueError(f"{args.dot}: DOT output cannot be encoded as UTF-8: {error}") from error
            with args.dot.open("xb") as dot_output:
                dot_output.write(dot_bytes)
        write_stdout(serialized)
    except (OSError, ValueError, TypeError, KeyError, AttributeError, OverflowError, RecursionError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
