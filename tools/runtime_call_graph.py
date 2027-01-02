import argparse
import heapq
import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import performance_capture
import trace_digest


OFFSET = re.compile(r"0x[0-9a-f]+\Z")


def _validate_unresolved_selection(unresolved_only, unresolved_endpoint):
    if unresolved_endpoint not in (None, "consumer", "provider", "both"):
        raise ValueError("unresolved_endpoint must be consumer, provider, both or None")
    if unresolved_only and unresolved_endpoint is not None:
        raise ValueError("unresolved_only cannot be combined with unresolved_endpoint")


def _count(value, location):
    if isinstance(value, bool) or not isinstance(value, int) or value < 0:
        raise ValueError(f"{location}: expected a non-negative integer")
    return value


def _image(value, location, needs_address):
    if not isinstance(value, dict):
        raise ValueError(f"{location}: expected an object")
    module, offset = value.get("module"), value.get("offset")
    if module is not None and (not isinstance(module, str) or not module):
        raise ValueError(f"{location}.module: expected a non-empty string or null")
    if offset is not None and (not isinstance(offset, str) or not OFFSET.fullmatch(offset)):
        raise ValueError(f"{location}.offset: expected a lowercase hexadecimal offset or null")
    if (module is None) != (offset is None):
        raise ValueError(f"{location}: module and offset must both be resolved or both be null")
    result = {"module": module, "offset": offset}
    if needs_address:
        address = value.get("address")
        if not isinstance(address, str) or not OFFSET.fullmatch(address):
            raise ValueError(f"{location}.address: expected a lowercase hexadecimal address")
        result["address"] = address
    return result


def _matches(consumer, provider, library, selection):
    from_module, to_module, import_library, unresolved_only, unresolved_endpoint = selection
    if unresolved_endpoint == "consumer":
        unresolved = consumer is None
    elif unresolved_endpoint == "provider":
        unresolved = provider is None
    elif unresolved_endpoint == "both":
        unresolved = consumer is None and provider is None
    else:
        unresolved = not unresolved_only or consumer is None or provider is None
    return ((from_module is None or consumer == from_module)
            and (to_module is None or provider == to_module)
            and (import_library is None or library == import_library)
            and unresolved)


def _rank(edge):
    return (-edge["calls"], edge["consumer"]["module"] or "", edge["consumer"]["offset"] or "",
            edge["import"]["library"], edge["import"]["name"], edge["provider"]["module"] or "",
            edge["provider"]["offset"] or "", edge["consumer"]["address"], edge["provider"]["address"])


def load_graph(path, *, limit=None, consumer=None, provider=None, library=None, unresolved_only=False,
               unresolved_endpoint=None):
    try:
        value = performance_capture.strict_json(Path(path).read_bytes(), str(path))
    except (OSError, UnicodeError, json.JSONDecodeError, ValueError) as error:
        raise ValueError(f"cannot read graph {path}: {error}") from error
    return validate_graph(value, path, limit=limit, consumer=consumer, provider=provider, library=library,
                          unresolved_only=unresolved_only, unresolved_endpoint=unresolved_endpoint)


def validate_graph(value, path, *, limit=None, consumer=None, provider=None, library=None, unresolved_only=False,
                   unresolved_endpoint=None):
    _validate_unresolved_selection(unresolved_only, unresolved_endpoint)
    if not isinstance(value, dict):
        raise ValueError(f"{path}: expected a graph object")
    version = value.get("version")
    if isinstance(version, bool) or not isinstance(version, int) or version != 1:
        raise ValueError(f"{path}.version: unsupported graph format")
    total_calls = _count(value.get("total_calls"), f"{path}.total_calls")
    dropped = _count(value.get("dropped_callsite_events"), f"{path}.dropped_callsite_events")
    edges = value.get("edges")
    if not isinstance(edges, list):
        raise ValueError(f"{path}.edges: expected an array")
    aggregate = {}
    selection = (consumer, provider, library, unresolved_only, unresolved_endpoint)
    filtered = any(value is not None for value in selection[:3]) or unresolved_only or unresolved_endpoint is not None
    for index, edge in enumerate(edges):
        location = f"{path}.edges[{index}]"
        if not isinstance(edge, dict):
            raise ValueError(f"{location}: expected an object")
        calls = _count(edge.get("calls"), f"{location}.calls")
        if calls == 0:
            raise ValueError(f"{location}.calls: expected a positive count")
        consumer = _image(edge.get("consumer"), f"{location}.consumer", True)
        imported = edge.get("import")
        if not isinstance(imported, dict):
            raise ValueError(f"{location}.import: expected an object")
        library, name = imported.get("library"), imported.get("name")
        if not isinstance(library, str) or not isinstance(name, str) or not name:
            raise ValueError(f"{location}.import: expected string library and non-empty name fields")
        provider = _image(edge.get("provider"), f"{location}.provider", True)
        if filtered and not _matches(consumer["module"], provider["module"], library, selection):
            continue
        key = (consumer["module"], consumer["offset"], consumer["address"], library, name,
               provider["module"], provider["offset"], provider["address"])
        if key not in aggregate:
            aggregate[key] = {"calls": 0, "consumer": consumer, "import": {"library": library, "name": name},
                              "provider": provider}
        aggregate[key]["calls"] += calls
    edges = aggregate.values()
    ordered = sorted(edges, key=_rank) if limit is None else heapq.nsmallest(limit, edges, key=_rank)
    return {"version": 1, "total_calls": total_calls, "dropped_callsite_events": dropped, "edges": ordered}


def _image_label(image):
    if image["module"] is None:
        return "<unresolved> (" + image.get("address", "") + ")"
    return image["module"] + "+" + image["offset"]


def _cell(value):
    return trace_digest.table_cell(" ".join(str(value).split()))


def _select_edges(graph, limit, consumer, provider, library, unresolved_only, unresolved_endpoint):
    _validate_unresolved_selection(unresolved_only, unresolved_endpoint)
    selection = (consumer, provider, library, unresolved_only, unresolved_endpoint)
    edges = [edge for edge in graph["edges"]
             if _matches(edge["consumer"]["module"], edge["provider"]["module"], edge["import"]["library"], selection)]
    return edges if limit is None else edges[:limit]


def report(graph, limit=None, consumer=None, provider=None, library=None, unresolved_only=False, unresolved_endpoint=None):
    edges = graph["edges"]
    if (limit is not None or consumer is not None or provider is not None or library is not None
            or unresolved_only or unresolved_endpoint is not None):
        edges = _select_edges(graph, limit, consumer, provider, library, unresolved_only, unresolved_endpoint)
    calls = sum(edge["calls"] for edge in edges)
    lines = ["# Runtime import provider graph", "",
             f"{calls} calls across {len(edges)} shown edges; {graph['dropped_callsite_events']} callsite events were not recorded.", "",
             "| Calls | Consumer | Import | Provider |", "| ---: | --- | --- | --- |"]
    for edge in edges:
        imported = edge["import"]
        import_label = imported["library"] + " / " + imported["name"]
        lines.append("| " + str(edge["calls"]) + " | " + _cell(_image_label(edge["consumer"])) + " | " +
                     _cell(import_label) + " | " + _cell(_image_label(edge["provider"])) + " |")
    return "\n".join(lines) + "\n"


def compare_graphs(baseline, current):
    destinations = [{}, {}]
    unresolved = [[], []]
    for index, graph in enumerate((baseline, current)):
        for edge in graph["edges"]:
            consumer, provider = edge["consumer"], edge["provider"]
            if consumer["module"] is None or provider["module"] is None:
                unresolved[index].append(edge)
                continue
            key = (consumer["module"], consumer["offset"], edge["import"]["library"], edge["import"]["name"])
            destinations[index].setdefault(key, set()).add((provider["module"], provider["offset"]))

    changes = []
    for key in sorted(destinations[0].keys() | destinations[1].keys()):
        old = destinations[0].get(key, set())
        new = destinations[1].get(key, set())
        added, removed = sorted(new - old), sorted(old - new)
        if added or removed:
            consumer_module, consumer_offset, library, name = key
            changes.append({"consumer": {"module": consumer_module, "offset": consumer_offset},
                            "import": {"library": library, "name": name},
                            "added": [{"module": module, "offset": offset} for module, offset in added],
                            "removed": [{"module": module, "offset": offset} for module, offset in removed]})
    return {"baseline": {"total_calls": baseline["total_calls"],
                         "dropped_callsite_events": baseline["dropped_callsite_events"]},
            "current": {"total_calls": current["total_calls"],
                        "dropped_callsite_events": current["dropped_callsite_events"]},
            "changes": changes, "unresolved": {"baseline": unresolved[0], "current": unresolved[1]}}


def comparison_report(comparison):
    before, after = comparison["baseline"], comparison["current"]
    lines = ["# Runtime import destination comparison", "",
             f"Dropped callsite events: baseline {before['dropped_callsite_events']}; "
             f"current {after['dropped_callsite_events']}.", ""]
    changes = comparison["changes"]
    if not changes:
        lines.extend(["No resolved import destinations changed.", ""])
    else:
        lines.extend(["| Consumer | Import | Added providers | Removed providers |",
                      "| --- | --- | --- | --- |"])
        for change in changes:
            consumer = _image_label(change["consumer"])
            imported = change["import"]["library"] + " / " + change["import"]["name"]
            added = ", ".join(_image_label(image) for image in change["added"]) or "—"
            removed = ", ".join(_image_label(image) for image in change["removed"]) or "—"
            lines.append("| " + _cell(consumer) + " | " + _cell(imported) + " | " +
                         _cell(added) + " | " + _cell(removed) + " |")
        lines.append("")
    unresolved = comparison["unresolved"]
    lines.extend(["## Unresolved evidence", "",
                  f"Baseline: {len(unresolved['baseline'])} unresolved edges; "
                  f"current: {len(unresolved['current'])} unresolved edges.", ""])
    for label in ("baseline", "current"):
        if unresolved[label]:
            lines.extend([f"### {label.title()}", "", "| Calls | Consumer | Import | Provider |",
                          "| ---: | --- | --- | --- |"])
            for edge in unresolved[label]:
                imported = edge["import"]["library"] + " / " + edge["import"]["name"]
                lines.append("| " + str(edge["calls"]) + " | " + _cell(_image_label(edge["consumer"])) +
                             " | " + _cell(imported) + " | " + _cell(_image_label(edge["provider"])) + " |")
            lines.append("")
    return "\n".join(lines)


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="summarize actual imported-function providers observed by APS5_TRACE_CALLS")
    parser.add_argument("graph", type=Path, help="JSON written through APS5_TRACE_CALLS_GRAPH_FILE")
    parser.add_argument("--compare", type=Path, help="compare this graph against the positional baseline graph")
    parser.add_argument("--consumer", help="keep edges from this loaded consumer module")
    parser.add_argument("--provider", help="keep edges resolved in this host provider module")
    parser.add_argument("--library", help="keep imports from this guest library")
    parser.add_argument("--limit", type=int, help="show at most this many edges")
    parser.add_argument("--unresolved", action="store_true", help="show edges with an unresolved consumer or provider image")
    parser.add_argument("--unresolved-endpoint", choices=("consumer", "provider", "both"),
                        help="show edges with an unresolved consumer, provider, or both endpoints")
    parser.add_argument("--json", action="store_true", help="write the validated, aggregated graph as JSON")
    args = parser.parse_args(argv)
    if args.limit is not None and args.limit < 0:
        parser.error("--limit must be non-negative")
    if args.unresolved and args.unresolved_endpoint is not None:
        parser.error("--unresolved cannot be combined with --unresolved-endpoint")
    if args.compare is not None and (args.consumer is not None or args.provider is not None or args.library is not None
                                     or args.limit is not None or args.unresolved
                                     or args.unresolved_endpoint is not None):
        parser.error("--compare cannot be combined with graph filters or --limit")
    try:
        graph = load_graph(args.graph, limit=args.limit, consumer=args.consumer, provider=args.provider,
                           library=args.library, unresolved_only=args.unresolved,
                           unresolved_endpoint=args.unresolved_endpoint)
        if args.compare is not None:
            comparison = compare_graphs(graph, load_graph(args.compare))
            sys.stdout.write((json.dumps(comparison, ensure_ascii=False, indent=2) + "\n")
                             if args.json else comparison_report(comparison))
            return 0
        if args.json:
            sys.stdout.write(json.dumps(graph, ensure_ascii=False, indent=2) + "\n")
        else:
            sys.stdout.write(report(graph))
    except (OSError, ValueError) as error:
        print(f"runtime_call_graph: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
