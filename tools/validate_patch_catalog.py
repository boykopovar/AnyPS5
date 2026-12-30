import argparse
import errno
import io
import json
import os
import sys
import tomllib
from pathlib import Path

import suggest_patches


def write_stdout(text):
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


def unique_json_keys(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate JSON key {key!r}")
        result[key] = value
    return result


def evidence_summary(entries, records):
    stages = ("verification", "conversion", "launch", "gameplay")
    results = ("passed", "failed", "partial")
    by_stage = dict.fromkeys(stages, 0)
    by_result = dict.fromkeys(results, 0)
    by_stage_and_result = {stage: dict.fromkeys(results, 0) for stage in stages}
    with_evidence = without_evidence = invalid = 0
    for entry, validation in zip(entries, records):
        if not validation["valid"]:
            invalid += 1
            continue
        tested = entry.get("tested", [])
        if not tested:
            without_evidence += 1
            continue
        with_evidence += 1
        entry_stages = {record["stage"] for record in tested}
        entry_results = {record["result"] for record in tested}
        entry_pairs = {(record["stage"], record["result"]) for record in tested}
        for stage in entry_stages:
            by_stage[stage] += 1
        for result in entry_results:
            by_result[result] += 1
        for stage, result in entry_pairs:
            by_stage_and_result[stage][result] += 1
    return {"entriesWithEvidence": with_evidence, "entriesWithoutEvidence": without_evidence,
            "byStage": by_stage, "byResult": by_result, "byStageAndResult": by_stage_and_result,
            "invalidEntriesExcluded": invalid}


def render_evidence_summary(summary):
    lines = ["Catalog evidence summary (contributor claims; not independently verified):",
             f"  Entries with evidence: {summary['entriesWithEvidence']}",
             f"  Entries without evidence: {summary['entriesWithoutEvidence']}",
             "  Entries by stage and result:"]
    for stage, results in summary["byStageAndResult"].items():
        counts = ", ".join(f"{result} {count}" for result, count in results.items())
        lines.append(f"    {stage}: {counts}")
    lines.append(f"  Invalid entries excluded: {summary['invalidEntriesExcluded']}")
    return "\n".join(lines) + "\n"


def validate(directory, json_output=False, include_summary=False):
    index = Path(directory) / "index.json"
    try:
        entries = suggest_patches.read_catalog(directory, object_pairs_hook=unique_json_keys)
    except RecursionError as error:
        raise ValueError(f"index.json is nested too deeply (input: {index})") from error
    except ValueError as error:
        raise ValueError(f"{error} (input: {index})") from error
    seen_ids = {}
    errors = 0
    records = []
    for number, entry in enumerate(entries, 1):
        patch_name = entry.get("patch") if isinstance(entry, dict) else None
        label = f"Catalog entry {number} ({patch_name!r})" if isinstance(patch_name, str) else f"Catalog entry {number}"
        record = {"entry": number, "patch": patch_name if isinstance(patch_name, str) else None, "valid": True, "error": None}
        try:
            if not isinstance(entry, dict):
                raise ValueError("entry must be an object")
            for field in ("titleId", "contentVersion"):
                suggest_patches.single_line(entry.get(field), field)
            _, targets, metadata = suggest_patches.validate_entry(directory, entry)
            for name in targets:
                suggest_patches.relative_path(name)
            identifier = metadata.get("id")
            if identifier is not None:
                key = (entry["titleId"], entry["contentVersion"], identifier)
                prior_entries = seen_ids.setdefault(key, [])
                conflict = None
                for previous, previous_targets in prior_entries:
                    if not any(name in previous_targets and previous_targets[name] != digest for name, digest in targets.items()):
                        conflict = previous
                        break
                prior_entries.append((number, targets))
                if conflict is not None:
                    raise ValueError(f"duplicate id {identifier!r} for {key[0]} {key[1]} may match entry {conflict}")
        except (OSError, ValueError, tomllib.TOMLDecodeError) as error:
            record.update(valid=False, error=str(error))
            if not json_output:
                print(f"{label}: invalid: {error}", file=sys.stderr)
            errors += 1
        except RecursionError:
            record.update(valid=False, error="entry or patch file is nested too deeply")
            if not json_output:
                print(f"{label}: invalid: entry or patch file is nested too deeply", file=sys.stderr)
            errors += 1
        records.append(record)
    summary = evidence_summary(entries, records) if include_summary else None
    if json_output:
        output = {"entries": records, "total": len(entries), "invalid": errors}
        if summary is not None:
            output["evidenceSummary"] = summary
        write_stdout(json.dumps(output, ensure_ascii=False, allow_nan=False, indent=2) + "\n")
        return 2 if errors else 0
    if summary is not None:
        write_stdout(render_evidence_summary(summary))
    if errors:
        print(f"Catalog validation: {errors} invalid of {len(entries)} entries.", file=sys.stderr)
        return 2
    write_stdout(f"Catalog validation: {len(entries)} entries valid.\n")
    return 0


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="Validate every entry in a local patch catalog without game files")
    parser.add_argument("--catalog", required=True, type=Path, help="directory containing index.json and patch files")
    parser.add_argument("--json", action="store_true", help="write per-entry validation results as JSON")
    parser.add_argument("--summary", action="store_true", help="summarize declared evidence on valid entries")
    args = parser.parse_args(argv)
    try:
        try:
            catalog = args.catalog.resolve()
        except RuntimeError as error:
            raise ValueError(f"catalog path cannot be resolved: {error}") from error
        return validate(catalog, args.json, args.summary)
    except (OSError, ValueError, json.JSONDecodeError, tomllib.TOMLDecodeError) as error:
        if args.json:
            write_stdout(json.dumps({"error": str(error)}, ensure_ascii=False) + "\n")
        else:
            print(f"Catalog validation: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
