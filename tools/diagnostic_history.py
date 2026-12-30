import hashlib
import json
import os
from pathlib import Path
import re
import stat
import zlib

import diagnostic_engine as engine


def source_links(library, name, cache):
    if not re.fullmatch(r"lib[A-Za-z0-9_]+", library or "") or not re.fullmatch(r"\w+", name, re.ASCII):
        return {}
    root = engine.ROOT.parent
    if library not in cache:
        lines = {}
        links = {}
        for path in (root / "core/libs/prx" / library / "Export.cpp", root / "docs/dev/debt" / (library + ".md")):
            try:
                if path.resolve() != path or not path.is_file():
                    continue
                relative = path.relative_to(root).as_posix()
                if path.suffix == ".md":
                    links["debt"] = relative
                else:
                    for index, line in enumerate(path.read_text(encoding="utf8").splitlines(), 1):
                        match = re.search(r"\bAPS5_VABI\s+(\w+)\s*\(", line)
                        if match:
                            lines.setdefault(match[1], f"{relative}:{index}")
            except (OSError, UnicodeError, ValueError):
                continue
        cache[library] = links, lines
    links, lines = cache[library]
    return {**links, **({"declaration": lines[name]} if name in lines else {})}


def snapshot(path, data):
    if not isinstance(data, dict) or data.get("format") != "anyps5-report":
        raise ValueError("expected an AnyPS5 run report")
    digest = hashlib.sha256(json.dumps(data, sort_keys=True, allow_nan=False).encode()).hexdigest()
    item = {"id": engine.identifier(path.name), "artifact": path.name, "quality": {"warnings": []}, "findings": []}
    engine.run_data(item, data)
    title = data["game"].get("titleId")
    run_id = data["run"].get("id")
    if any(value is not None and not isinstance(value, str) for value in (title, run_id)):
        raise ValueError("invalid title or run identifier")
    return {"run_key": engine.identifier(run_id or digest), "sha256": digest, "title": title or None,
            "version": data["game"].get("contentVersion"), "stage": data["run"].get("stage"),
            "warnings": item["quality"]["warnings"], "coverage": data["coverage"]["missing"],
            "findings": item["findings"], "artifact": path.name}


def report_paths(folder, errors):
    if folder.is_symlink() or getattr(folder.lstat(), "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
        raise ValueError("choose a regular report or directory, not a link")
    if not folder.is_dir():
        if not folder.is_file():
            raise ValueError("expected a regular file or a directory")
        yield folder
        return
    for base, dirs, files in os.walk(folder, onerror=lambda exc: errors.append(str(exc))):
        for name in dirs[:] + files:
            path = Path(base) / name
            try:
                info = path.lstat()
                if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
                    if name in dirs:
                        dirs.remove(name)
                    continue
                if stat.S_ISREG(info.st_mode) and name.lower().endswith((".json", ".json.gz")):
                    yield path
            except OSError as error:
                if name in dirs:
                    dirs.remove(name)
                errors.append(str(error))
        dirs.sort()


def aggregate_runs(options):
    errors = []
    runs = {}
    seen_reports = set()
    conflicts = set()
    ignored = duplicates = 0
    for path in sorted(report_paths(options.path, errors)):
        try:
            data = engine.read_document(path)
            if isinstance(data, dict) and data.get("format") != "anyps5-report":
                ignored += 1
                continue
            run = snapshot(path, data)
        except (OSError, EOFError, ValueError, TypeError, KeyError, AttributeError, IndexError,
                ArithmeticError, RecursionError, zlib.error) as error:
            errors.append(f"{path.name} - {error}")
            continue
        if run["sha256"] in seen_reports:
            duplicates += 1
            continue
        seen_reports.add(run["sha256"])
        key = run["run_key"]
        if key in runs:
            conflicts.add(key)
        else:
            runs[key] = run
    for key in sorted(conflicts):
        del runs[key]
        errors.append(f"Excluded conflicting reports for run {key}")
    if not runs and not errors:
        raise ValueError("no run reports found")
    groups = {}
    evidence = []
    links = {}
    for key, run in runs.items():
        if run["warnings"] or not run["coverage"]:
            errors.append(f"{run['artifact']} - partial report or missing call coverage")
        for entry in run["findings"]:
            detail = entry["evidence"]
            if entry["category"] == "missing":
                library, name = detail["library"], detail["name"]
                subject = (library or "unknown library") if options.group_by == "library" else entry["subject"]
                identity = [library] if options.group_by == "library" else [library, name]
                if options.full:
                    detail["links"] = source_links(library, name, links)
            elif options.group_by == "finding":
                subject = entry["subject"]
                identity = [subject]
            else:
                continue
            group_id = engine.identifier(options.group_by, entry["category"], identity)
            group = groups.setdefault(group_id, {"group": group_id, "subject": subject, "titles": set(),
                                                 "runs": set(), "calls": 0, "sample": entry["id"]})
            group["runs"].add(key)
            if run["title"]:
                group["titles"].add(run["title"])
            group["calls"] += detail.get("calls", 0)
            if options.full:
                evidence.append({"group": group_id, "run_key": key, "title": run["title"], "sha256": run["sha256"],
                                 "finding": entry})
    for group in groups.values():
        for field in ("titles", "runs"):
            group[field] = len(group[field])
    ranked = sorted(groups.values(), key=lambda g: (-g[options.rank_by], g["subject"], g["group"]))
    return {"format": "diagnostic-aggregate", "status": "incomplete" if errors else "complete", "errors": errors,
            "runs": len(runs), "duplicates": duplicates, "ignored": ignored, "group_by": options.group_by,
            "unknown_titles": sum(not run["title"] for run in runs.values()), "rank_by": options.rank_by,
            "groups": ranked if options.full else ranked[:options.top], "total_groups": len(groups),
            "limitation": "Observed calls do not establish a blocker. Titles count known IDs only.",
            **({"evidence": evidence} if options.full else {})}


def evidence_index(options):
    if not options.path.is_file():
        raise ValueError("expected a regular evidence archive")
    data = engine.read_document(options.path)
    if (not isinstance(data, dict) or data.get("format") != "diagnostic-aggregate" or data.get("schema_version") != 1
            or not isinstance(data.get("evidence"), list)):
        raise ValueError("expected an aggregate saved with --full --output")
    rows = [row for row in data["evidence"] if (row["group"] == options.group if options.group
            else row["finding"]["id"] == options.finding)]
    if not rows:
        raise ValueError("no matching evidence")
    return {"status": data["status"], "errors": data["errors"], "matches": len(rows), "evidence": rows[:options.top]}


def compare_series(options):
    if any(not path.is_file() for path in options.paths):
        raise ValueError("history expects regular report files")
    runs = [snapshot(path, engine.read_document(path)) for path in options.paths]
    if len(runs) < 2:
        raise engine.DiagnosticError(2, "history requires at least two reports in chronological order")
    if not runs[0]["title"] or len({run["title"] for run in runs}) != 1:
        raise ValueError("expected reports with the same known title ID")
    if len({run["run_key"] for run in runs}) != len(runs):
        raise ValueError("repeated run ID in history")
    seen = set()
    transitions = []
    previous = None
    for index, run in enumerate(runs):
        current = {f["category"] + "/" + f["subject"] for f in run.pop("findings")}
        if previous is not None:
            before = runs[index - 1]
            reasons = []
            for field in ("version", "stage"):
                if not before[field] or before[field] == "unknown" or before[field] != run[field]:
                    reasons.append(f"changed or unknown {field}")
            if any(r["warnings"] or not r["coverage"] for r in (before, run)):
                reasons.append("partial coverage")
            transitions.append({"from": before["artifact"], "to": run["artifact"], "limitations": reasons,
                                "first_observed": sorted(current - seen), "persistent": sorted(current & previous),
                                "seen_again": sorted((current - previous) & seen),
                                "unconfirmed" if reasons else "no_longer_observed": sorted(previous - current)})
        seen.update(current)
        previous = current
    return {"runs": runs, "transitions": transitions, "status": "incomplete" if any(
            t["limitations"] for t in transitions) else "complete",
            "limitation": "Input order defines chronology. Check scene and build before attributing changes."}
