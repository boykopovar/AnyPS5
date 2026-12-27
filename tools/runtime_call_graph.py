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
    from_module, to_module, import_library, unresolved_only = selection
    return ((from_module is None or consumer == from_module)
            and (to_module is None or provider == to_module)
            and (import_library is None or library == import_library)
            and (not unresolved_only or consumer is None or provider is None))


def _rank(edge):
    return (-edge["calls"], edge["consumer"]["module"] or "", edge["consumer"]["offset"] or "",
            edge["import"]["library"], edge["import"]["name"], edge["provider"]["module"] or "",
            edge["provider"]["offset"] or "", edge["consumer"]["address"])


def load_graph(path, *, limit=None, consumer=None, provider=None, library=None, unresolved_only=False):
    try:
        value = performance_capture.strict_json(Path(path).read_bytes(), str(path))
    except (OSError, UnicodeError, json.JSONDecodeError, ValueError) as error:
        raise ValueError(f"cannot read graph {path}: {error}") from error
    return validate_graph(value, path, limit=limit, consumer=consumer, provider=provider, library=library,
                          unresolved_only=unresolved_only)


def validate_graph(value, path, *, limit=None, consumer=None, provider=None, library=None, unresolved_only=False):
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
    selection = (consumer, provider, library, unresolved_only)
    filtered = any(value is not None for value in selection[:3]) or unresolved_only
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


def _select_edges(graph, limit, consumer, provider, library, unresolved_only):
    selection = (consumer, provider, library, unresolved_only)
    edges = [edge for edge in graph["edges"]
             if _matches(edge["consumer"]["module"], edge["provider"]["module"], edge["import"]["library"], selection)]
    return edges if limit is None else edges[:limit]


def report(graph, limit=None, consumer=None, provider=None, library=None, unresolved_only=False):
    edges = graph["edges"]
    if limit is not None or consumer is not None or provider is not None or library is not None or unresolved_only:
        edges = _select_edges(graph, limit, consumer, provider, library, unresolved_only)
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


def provider_breakdown(graph, limit=None):
    groups = {}
    for edge in graph["edges"]:
        provider = edge["provider"]
        provider_key = ((provider["module"], provider["offset"], None) if provider["module"] is not None
                        else (None, None, provider["address"]))
        imported = edge["import"]
        key = (imported["library"], imported["name"], *provider_key)
        if key not in groups:
            groups[key] = {"calls": 0, "consumer_sites": set(),
                           "import": {"library": imported["library"], "name": imported["name"]},
                           "provider": {"module": provider_key[0], "offset": provider_key[1]}}
            if provider_key[0] is None:
                groups[key]["provider"]["address"] = provider_key[2]
        group = groups[key]
        group["calls"] += edge["calls"]
        consumer = edge["consumer"]
        group["consumer_sites"].add((consumer["module"], consumer["offset"], consumer["address"]))
    ordered = sorted(groups.values(), key=lambda group: (-group["calls"], group["import"]["library"],
                     group["import"]["name"], group["provider"]["module"] or "",
                     group["provider"]["offset"] or "", group["provider"].get("address", "")))
    if limit is not None:
        ordered = ordered[:limit]
    for group in ordered:
        group["consumer_sites"] = len(group["consumer_sites"])
    return {"version": graph["version"], "total_calls": graph["total_calls"],
            "dropped_callsite_events": graph["dropped_callsite_events"], "providers": ordered}


def provider_breakdown_report(result):
    groups = result["providers"]
    calls = sum(group["calls"] for group in groups)
    lines = ["# Runtime import provider breakdown", "",
             f"{calls} calls across {len(groups)} shown import/provider groups; "
             f"{result['dropped_callsite_events']} callsite events were not recorded.", "",
             "| Calls | Consumer sites | Import | Provider |", "| ---: | ---: | --- | --- |"]
    for group in groups:
        imported = group["import"]["library"] + " / " + group["import"]["name"]
        lines.append("| " + str(group["calls"]) + " | " + str(group["consumer_sites"]) + " | " +
                     _cell(imported) + " | " + _cell(_image_label(group["provider"])) + " |")
    return "\n".join(lines) + "\n"


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="summarize actual imported-function providers observed by APS5_TRACE_CALLS")
    parser.add_argument("graph", type=Path, help="JSON written through APS5_TRACE_CALLS_GRAPH_FILE")
    parser.add_argument("--consumer", help="keep edges from this loaded consumer module")
    parser.add_argument("--provider", help="keep edges resolved in this host provider module")
    parser.add_argument("--library", help="keep imports from this guest library")
    parser.add_argument("--limit", type=int, help="show at most this many edges")
    parser.add_argument("--unresolved", action="store_true", help="show edges with an unresolved consumer or provider image")
    parser.add_argument("--provider-breakdown", action="store_true",
                        help="group calls and distinct consumer sites by import and observed provider")
    parser.add_argument("--json", action="store_true", help="write the validated, aggregated graph as JSON")
    args = parser.parse_args(argv)
    if args.limit is not None and args.limit < 0:
        parser.error("--limit must be non-negative")
    try:
        graph = load_graph(args.graph, limit=None if args.provider_breakdown else args.limit,
                           consumer=args.consumer, provider=args.provider,
                           library=args.library, unresolved_only=args.unresolved)
        if args.provider_breakdown:
            result = provider_breakdown(graph, limit=args.limit)
            sys.stdout.write((json.dumps(result, ensure_ascii=False, indent=2) + "\n")
                             if args.json else provider_breakdown_report(result))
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
