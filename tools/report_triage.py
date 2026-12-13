"""Rank recorded stops across titles and cluster comparable crashes.

Pass version 1 run reports in build order. --symbols searches local source and
debt files. --nid-db accepts a local nid_names database. Optional --stacks
maps run IDs to arrays of symbol names or module+offset strings in JSON.
Raw addresses alone carry no identity. Clusters are leads, not diagnoses.
"""

import argparse
import hashlib
import json
import re
from collections import defaultdict
from pathlib import Path

import nid_names
from run_report_summary import read_report, triage_record


def analyze_blockers(report):
    run_id, identity, record = triage_record(report)
    outcome, coverage, recovered, incomplete, functions = record
    stop = report["stop"]
    match = re.fullmatch(r"Called (?:(\S+) )?(\S+), which is not implemented\.", stop.get("message") or "")
    fatal = match.groups() if match and outcome[2] == "missing-function" else None
    reached = [{"library": lib, "function": name, "calls": count, "fatal": (lib, name) == fatal}
               for (lib, name), count in functions.items()]
    if fatal and fatal not in functions:
        reached.append({"library": fatal[0], "function": fatal[1], "calls": None, "fatal": True})
    return dict(id=run_id, title=identity[0], version=identity[1], build=identity[2] or identity[3],
                modified=identity[4], os=report["system"].get("os"), stage=outcome[1],
                exit=outcome[0], stop=outcome[2], coverage=coverage, incomplete=incomplete or recovered,
                reached=reached, unsupported=report["shaders"].get("unsupported")
                if report["coverage"]["unsupported"] else None)


def rank_blockers(runs):
    groups = defaultdict(lambda: defaultdict(set))
    for run in runs:
        title = run["title"]
        if not title:
            continue
        for item in run["reached"]:
            row = groups[item["library"], item["function"]]
            row["titles"].add(title)
            row["versions"].add((title, run["version"]))
            if item["fatal"]:
                row["fatal"].add(title)
                if run["stage"] in ("loads", "starts", "first-draw"):
                    row["early"].add(title)
    rows = [dict(library=lib, function=name, titles=sorted(row["titles"]), versions=len(row["versions"]),
                 fatal_titles=len(row["fatal"]), pre_present_stops=len(row["early"]))
            for (lib, name), row in groups.items()]
    return sorted(rows, key=lambda r: (-r["fatal_titles"], -len(r["titles"]), -r["pre_present_stops"],
                                      r["library"] or "", r["function"]))


def normalize(text):
    text = re.sub(r"\b(?:tid|thread)[ :=#]+\d+\b", "thread", text, flags=re.I)
    return re.sub(r"(?<![+\w])0x[0-9a-f]+\b", "<address>", text, flags=re.I).strip()


def cluster_crashes(entries, stacks):
    groups = defaultdict(list)
    for run, report in entries:
        if run["stop"] not in ("crash", "assert") and run["exit"] not in ("crash", "abort"):
            continue
        frames = stacks.get(run["id"], [])
        if not isinstance(frames, list) or not all(isinstance(f, str) for f in frames):
            raise ValueError("expected a list of stack symbols")
        symbols = [normalize(f) for f in frames if normalize(f) not in ("", "<address>")]
        stop = report["stop"]
        signature = (run["stop"], normalize(stop.get("message") or ""), stop.get("source"), tuple(symbols[:8]))
        groups[signature].append(run)
    clusters = []
    for key, rows in groups.items():
        digest = hashlib.sha256(json.dumps(key).encode()).hexdigest()[:16]
        clusters.append(dict(fingerprint=digest, evidence="stack" if key[3] else "stop only",
                             reports=len(rows), titles=sorted({r["title"] for r in rows if r["title"]}),
                             systems=sorted({r["os"] for r in rows if r["os"]}),
                             builds=list(dict.fromkeys(r["build"] for r in rows)),
                             runs=[r["id"] for r in rows]))
    return sorted(clusters, key=lambda row: (-row["reports"], row["fingerprint"]))


def annotate(rows, db):
    locations = defaultdict(list)
    names = {row["function"] for row in rows}
    aliases = {}
    if names:
        for path in nid_names.source_files(nid_names.PRX):
            for nid, name in nid_names.source_aliases(path.read_text(encoding="utf-8")):
                canonical = re.sub(r"_nid_no_patch(?:_cut)?$", "", nid_names.strip_nid_postfix(name))
                for key in (name, canonical, nid):
                    if key in names:
                        aliases.setdefault(key, nid)
    for row in rows:
        name = row["function"]
        nid = aliases.get(name, name if name in db else None)
        row["nid"] = nid or nid_names.compute_nid(nid_names.strip_nid_postfix(name))
        row["symbol"] = db.get(row["nid"], name)
    if rows:
        for entry in nid_names.source_locations({row["nid"] for row in rows}):
            locations[entry["nid"]].append(entry)
    root = (nid_names.ROOT / "docs/dev/debt").resolve()
    for row in rows:
        row["sources"] = locations[row["nid"]]
        row["debt_lines"] = []
        library = row["library"] or ""
        if not re.fullmatch(r"[A-Za-z0-9_.-]{1,64}", library) or ".." in library or library == ".":
            continue
        try:
            debt = (root / (library + ".md")).resolve(strict=True)
            if debt.parent != root or debt.suffix != ".md" or not debt.is_file():
                continue
            lines = debt.read_text(encoding="utf-8").splitlines()
        except (OSError, RuntimeError):
            continue
        pattern = re.compile(r"(?<!\w)" + re.escape(row["symbol"]) + r"(?!\w)")
        row["debt_lines"] = [i for i, line in enumerate(lines, 1) if pattern.search(line)]


def analyze(reports, stacks):
    entries = {}
    for report in reports:
        run = analyze_blockers(report)
        previous = entries.setdefault(run["id"], (run, report))
        if previous[1] != report:
            raise ValueError("conflicting reports with the same run ID")
    runs = [pair[0] for pair in entries.values()]
    return dict(runs=runs, priority=rank_blockers(runs), crashes=cluster_crashes(entries.values(), stacks))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reports", type=Path, nargs="+")
    parser.add_argument("--symbols", action="store_true")
    parser.add_argument("--nid-db", type=Path)
    parser.add_argument("--stacks", type=Path)
    args = parser.parse_args()
    try:
        result = analyze(map(read_report, args.reports), read_report(args.stacks) if args.stacks else {})
        if args.symbols or args.nid_db:
            annotate(result["priority"], nid_names.read_db(args.nid_db) if args.nid_db else {})
        print(json.dumps(result, indent=2))
    except (OSError, ValueError, TypeError, KeyError, AttributeError, OverflowError, RecursionError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
