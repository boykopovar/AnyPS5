import argparse
from collections import Counter, defaultdict
import errno
import io
import json
import math
import os
import re
import sys
from pathlib import Path

from performance_compare import unique_json_object


DIAGNOSTIC_PREVIEW_LIMIT = 5
MAX_REPORT_COUNT = (1 << 53) - 1


def text(value):
    if not isinstance(value, str) or not value:
        return "unknown"
    return "".join(character if character.isprintable() else " " for character in value)


def is_finite_number(value):
    return type(value) is int or (type(value) is float and math.isfinite(value))


def number_text(value):
    return str(value) if is_finite_number(value) else "unknown"


def display_count(value):
    if type(value) is float and value.is_integer() and 0 <= value <= MAX_REPORT_COUNT:
        return int(value)
    return value if type(value) is int and value >= 0 else None


def count_text(value, noun):
    value = display_count(value)
    return f"{number_text(value)} {noun}{'' if value == 1 else 's'}"


def diagnostic_entries(report, section, key):
    entries = report[section].get(key, [])
    if not isinstance(entries, list) or any(not isinstance(entry, dict) for entry in entries):
        raise ValueError(f"report field '{section}.{key}' must be an array of objects")
    return entries


def counted_entries(report, section, key, counter):
    entries = diagnostic_entries(report, section, key)
    return [item if display_count(item.get(counter)) else {**item, counter: None} for item in entries]


def total_count(items, key):
    counts = [item.get(key, 0) for item in items if isinstance(item, dict)]
    if all(type(count) is int and count >= 0 for count in counts):
        return sum(counts)
    counts = [display_count(count) for count in counts]
    if any(count is None or count > MAX_REPORT_COUNT for count in counts):
        return None
    return sum(counts)


def diagnostic_summary(items, key, unit, noun, omitted):
    if display_count(omitted):
        if not items:
            return "no entries retained"
        noun = f"retained {noun}"
    total = total_count(items, key)
    return f"{count_text(total, unit)} across {count_text(len(items), noun)}"


def validate_recipe(recipe):
    if (not isinstance(recipe, dict) or recipe.get("format") != "anyps5-recipe"
            or type(recipe.get("version")) is not int or recipe["version"] != 1):
        raise ValueError("expected an AnyPS5 run recipe, version 1")
    environment = recipe.get("environment")
    if environment is not None and (not isinstance(environment, dict) or any(not isinstance(k, str) or not isinstance(v, str) for k, v in environment.items())):
        raise ValueError("recipe field 'environment' must be an object of strings")
    config_files = recipe.get("configFiles")
    if config_files is not None and (not isinstance(config_files, list) or any(not isinstance(item, str) for item in config_files)):
        raise ValueError("recipe field 'configFiles' must be an array of strings")
    input_setup = recipe.get("input")
    if input_setup is not None and not isinstance(input_setup, dict):
        raise ValueError("recipe field 'input' must be an object")


def format_ms(value):
    return f"{value}.00" if type(value) is int else f"{value:.2f}"


def render_build(build):
    if not isinstance(build, dict):
        return None
    parts = []
    if isinstance(build.get("release"), str) and build["release"]:
        parts.append(text(build["release"]))
    if isinstance(build.get("commit"), str) and build["commit"]:
        commit = text(build["commit"])
        parts.append(f"commit {commit[:12]}")
    modified = build.get("modified")
    if type(modified) is bool:
        parts.append("modified" if modified else "clean")
    return ", ".join(parts) if parts else None


def red_zone_count(value):
    if type(value) is int:
        return value if 0 <= value <= MAX_REPORT_COUNT else None
    if type(value) is float and math.isfinite(value) and value.is_integer():
        integer = int(value)
        return integer if 0 <= integer <= MAX_REPORT_COUNT else None
    return None


def render_red_zone(run):
    rz = run.get("redZone")
    if not isinstance(rz, dict):
        return None
    leaves = red_zone_count(rz.get("leaves"))
    unframed = red_zone_count(rz.get("unframed"))
    missing_bounds = red_zone_count(rz.get("imagesWithoutBounds"))
    if any(value is None for value in (leaves, unframed, missing_bounds)):
        return None
    summary = f"{unframed}/{leaves} unframed"
    if missing_bounds:
        summary += f", {count_text(missing_bounds, 'image')} without bounds"
    return summary


def render_frame_times(run):
    parts = []
    frame_ms = run.get("frameMs")
    if isinstance(frame_ms, dict):
        percentiles = []
        for label in ("p50", "p90", "p99"):
            value = frame_ms.get(label)
            if is_finite_number(value) and value >= 0:
                percentiles.append(f"{label} {format_ms(value)} ms")
        if percentiles:
            parts.append(", ".join(percentiles))
    longest = run.get("longestFrameMs")
    if is_finite_number(longest) and longest >= 0:
        parts.append(f"longest {format_ms(longest)} ms")
    return "; ".join(parts) if parts else None


def render_recipe(recipe, report_run_id):
    validate_recipe(recipe)
    lines = []
    recipe_run = recipe.get("run")
    recipe_run_id = recipe_run.get("id") if isinstance(recipe_run, dict) else None
    if isinstance(report_run_id, str) and isinstance(recipe_run_id, str) and report_run_id != recipe_run_id:
        lines.append("Warning: recipe run ID does not match report run ID")
    lines.append("Recipe settings:")
    environment = recipe.get("environment") or {}
    if environment:
        for name in sorted(environment):
            lines.append(f"  - {text(name)}={text(environment[name])}")
    else:
        lines.append("  - environment: none recorded")
    config_files = recipe.get("configFiles") or []
    if config_files:
        lines.append("  - config files: " + ", ".join(text(item) for item in config_files))
    input_setup = recipe.get("input") or {}
    input_parts = []
    for key in ("script", "replay", "record", "recording"):
        if isinstance(input_setup.get(key), str) and input_setup[key]:
            input_parts.append(f"{key}={text(input_setup[key])}")
    loop_ms = input_setup.get("scriptLoopMs")
    if type(loop_ms) is int and loop_ms > 0:
        input_parts.append(f"scriptLoopMs={loop_ms}")
    if input_setup.get("live") is True:
        input_parts.append("live=true")
    if input_setup.get("keyboardIgnored") is True:
        input_parts.append("keyboardIgnored=true")
    if input_parts:
        lines.append("  - input: " + ", ".join(input_parts))
    if input_setup.get("recordingTruncated") is True:
        lines.append("Warning: input recording was truncated. Replay holds the last recorded state.")
    return lines


def render(report, recipe=None):
    validate_report(report)
    game = report["game"]
    system = report["system"]
    run = report["run"]
    coverage = report["coverage"]
    shaders = report["shaders"]
    truncated = report["truncated"]
    stop = report["stop"]

    title = text(game.get("name"))
    if game.get("titleId"):
        title += f" ({text(game['titleId'])})"
    lines = ["AnyPS5 run summary", f"Generated: {text(report.get('generated'))}"]
    build_summary = render_build(report.get("anyps5"))
    if build_summary:
        lines.append(f"Build: {build_summary}")
    lines.append(f"Game: {title}")

    result = text(run.get("exit"))
    if run.get("exitCode") is not None:
        result += f" (exit code {number_text(run['exitCode'])})"
    lines.append(f"Result: {result}")
    stage = text(run.get("stage"))
    milestone = {"loads": "loaded", "starts": "started", "first-draw": "firstDraw", "presents": "firstPresent"}.get(run.get("stage"))
    reached = run.get("milestones", {}).get(milestone) if coverage.get("milestones") and milestone else None
    runtime = f"{number_text(run.get('seconds'))} seconds" if is_finite_number(run.get("seconds")) and run["seconds"] >= 0 else "unknown"
    if is_finite_number(reached) and reached >= 0:
        lines.append(f"Progress: {stage} at {number_text(reached)} seconds; total runtime {runtime}")
    else:
        lines.append(f"Progress: {stage}; total runtime {runtime}")

    if coverage.get("milestones"):
        frames = display_count(run.get("framesPresented"))
        frame_summary = count_text(frames, "frame") if frames is not None else "unknown frame count"
        has_intervals = frames is not None and frames > 1
        fps = run.get("averageFps")
        if has_intervals and is_finite_number(fps) and fps >= 0:
            fps_text = f"{fps}.00" if type(fps) is int else f"{fps:.2f}"
            frame_summary += f", {fps_text} average FPS"
        elif has_intervals:
            frame_summary += ", average FPS unavailable"
        lines.append(f"Rendering: {frame_summary}")
        frame_times = render_frame_times(run) if has_intervals else None
        if frame_times:
            lines.append(f"Frame times: {frame_times}")
    else:
        lines.append("Rendering: milestone data was not collected")
    red_zone = render_red_zone(run)
    if red_zone:
        lines.append(f"Red-zone: {red_zone}")

    gpu = system.get("gpu")
    gpu_name = gpu.get("name") if isinstance(gpu, dict) else None
    os_name = text(system.get("os"))
    system_summary = [{"linux": "Linux", "windows": "Windows", "macos": "macOS"}.get(os_name, os_name), text(system.get("osVersion"))]
    if system.get("cpu"):
        system_summary.append(text(system["cpu"]))
    if system.get("ramGiB") is not None:
        system_summary.append(f"{number_text(system['ramGiB'])} GiB RAM")
    if gpu_name:
        system_summary.append(text(gpu_name))
    lines.append("System: " + ", ".join(system_summary))

    stop_summary = text(stop.get("kind"))
    if stop.get("reason"):
        stop_summary += f" ({text(stop['reason'])})"
    if stop.get("source"):
        stop_summary += f" at {text(stop['source'])}"
    if stop.get("message"):
        stop_summary += f": {text(stop['message'])}"
    lines.append(f"Stop: {stop_summary}")

    if coverage.get("missing"):
        functions = counted_entries(report, "missing", "functions", "calls")
        if "functions" in report["missing"]:
            summary = diagnostic_summary(functions, "calls", "call", "function", truncated.get("functions"))
            lines.append(f"Missing functions: {summary}")
        else:
            lines.append("Missing functions: unavailable")
        for item in functions[:DIAGNOSTIC_PREVIEW_LIMIT]:
            library = text(item.get("library"))
            lines.append(f"  - {library}::{text(item.get('name'))} ({count_text(item.get('calls', 0), 'call')})")
        if len(functions) > DIAGNOSTIC_PREVIEW_LIMIT:
            remaining = len(functions) - DIAGNOSTIC_PREVIEW_LIMIT
            lines.append(f"  - {remaining} more function{'' if remaining == 1 else 's'} in the full report")
        if truncated.get("functions", 0):
            lines.append(f"  - {count_text(truncated['functions'], 'additional function')} omitted")
    else:
        lines.append("Missing functions: not collected")

    if coverage.get("shaders"):
        compiled = display_count(shaders.get("compiled"))
        lines.append(f"Shaders: {number_text(compiled)} compiled, {count_text(shaders.get('failed'), 'failure')}")
    else:
        lines.append("Shaders: compilation data was not collected")
    if coverage.get("unsupported"):
        unsupported = counted_entries(report, "shaders", "unsupported", "count")
        if "unsupported" in shaders:
            summary = diagnostic_summary(unsupported, "count", "occurrence", "instruction", truncated.get("unsupported"))
            lines.append(f"Unsupported shader instructions: {summary}")
        else:
            lines.append("Unsupported shader instructions: unavailable")
        for item in unsupported[:DIAGNOSTIC_PREVIEW_LIMIT]:
            opcode_value = item.get("opcodeValue")
            name = item.get("opcode")
            instruction = name or (opcode_value if opcode_value is not None else "unknown instruction")
            if name and type(opcode_value) is int and 0 <= opcode_value <= 4294967295:
                instruction = f"{name} (opcode {opcode_value})"
            modifiers = item.get("modifiers")
            if modifiers is not None:
                if not isinstance(modifiers, list) or len(modifiers) > 16 or not all(
                        isinstance(entry, str) and re.fullmatch(r"[a-z0-9][a-z0-9-]{0,31}", entry) for entry in modifiers):
                    raise ValueError("invalid report field 'shaders.unsupported.modifiers'")
                if modifiers:
                    instruction = f"{instruction} with {', '.join(modifiers)}"
            lines.append(f"  - {text(item.get('encoding'))}: {text(str(instruction))} ({count_text(item.get('count', 0), 'occurrence')})")
        if len(unsupported) > DIAGNOSTIC_PREVIEW_LIMIT:
            remaining = len(unsupported) - DIAGNOSTIC_PREVIEW_LIMIT
            lines.append(f"  - {remaining} more instruction{'' if remaining == 1 else 's'} in the full report")
        if truncated.get("unsupported", 0):
            lines.append(f"  - {count_text(truncated['unsupported'], 'additional instruction')} omitted")
    else:
        lines.append("Unsupported shader instructions: not collected")

    if "graphics" in report:
        warnings = counted_entries(report, "graphics", "warnings", "count")
        identifiers = [item.get("id") for item in warnings]
        kinds = len(set(identifiers)) if all(isinstance(name, str) and name for name in identifiers) else None
        lines.append(f"Graphics warnings: {count_text(kinds, 'kind') if warnings else 'none'}")
        for item in warnings:
            first = item.get("firstSeconds")
            if not is_finite_number(first) or first < 0:
                first = None
            elapsed = "1 second" if first == 1 else f"{number_text(first)} seconds"
            lines.append(f"  - {text(item.get('id'))} ({count_text(item['count'], 'time')}, first after {elapsed})")

    if recipe is not None:
        lines.extend(render_recipe(recipe, run.get("id")))
    if run.get("recovered"):
        lines.append("Warning: recovered report; the run ended without writing its normal report")
    if run.get("incomplete"):
        lines.append("Warning: one or more observations were dropped")
    if any(display_count(value) for value in truncated.values()):
        lines.append("Warning: one or more diagnostic lists were truncated")
    lines.append("This summary uses only the fields present in the local run report; it does not upload data.")
    return "\n".join(lines)


def validate_report(report):
    if (not isinstance(report, dict) or report.get("format") != "anyps5-report"
            or type(report.get("version")) is not int or report["version"] != 1):
        raise ValueError("expected an AnyPS5 run report, version 1")
    for key in ("game", "system", "run", "coverage", "missing", "shaders", "truncated", "stop"):
        if not isinstance(report.get(key), dict):
            raise ValueError(f"report field {key!r} must be an object")
    graphics = report.get("graphics", {"warnings": []})
    if not isinstance(graphics, dict) or "warnings" not in graphics:
        raise ValueError("report field 'graphics' must be an object with 'warnings'")
    for key in ("milestones", "missing", "shaders", "unsupported"):
        if type(report["coverage"].get(key)) is not bool:
            raise ValueError(f"report field 'coverage.{key}' must be a boolean")
    for key in ("recovered", "incomplete"):
        if type(report["run"].get(key)) is not bool:
            raise ValueError(f"report field 'run.{key}' must be a boolean")


def triage_text(section, field, pattern, nullable=False):
    key = field.rsplit(".", 1)[-1]
    value = section.get(key, ...)
    if nullable and value is None:
        return None
    if not isinstance(value, str) or not re.fullmatch(pattern, value):
        raise ValueError(f"invalid report field '{field}'")
    return value


def triage_choice(section, field, choices):
    value = section.get(field.rsplit(".", 1)[-1])
    if value not in choices:
        raise ValueError(f"invalid report field '{field}'")
    return value


def triage_count(value, field, minimum=0):
    if type(value) is not int or not minimum <= value <= MAX_REPORT_COUNT:
        raise ValueError(f"invalid report field '{field}'")
    return value


def triage_record(report, *, validate_red_zone=True):
    validate_report(report)
    build = report.get("anyps5")
    if not isinstance(build, dict):
        raise ValueError("report field 'anyps5' must be an object")
    modified = build.get("modified", ...)
    if modified is not None and type(modified) is not bool:
        raise ValueError("invalid report field 'anyps5.modified'")
    game = report["game"]
    identity = (
        triage_text(game, "game.titleId", r"[A-Z]{4}[0-9]{5}", nullable=True),
        triage_text(game, "game.contentVersion", r"[0-9A-Za-z._-]{1,32}", nullable=True),
        triage_text(build, "anyps5.commit", r"[0-9a-f]{40}", nullable=True),
        triage_text(build, "anyps5.release", r"v[0-9A-Za-z][0-9A-Za-z._-]{0,63}", nullable=True),
        modified,
    )
    run = report["run"]
    stop = report["stop"]
    run_id = triage_text(run, "run.id", r"[0-9a-f]{32}")
    outcome = (
        triage_choice(run, "run.exit", ("clean", "crash", "abort", "killed")),
        triage_choice(run, "run.stage", ("unknown", "loads", "starts", "first-draw", "presents")),
        triage_choice(stop, "stop.kind",
                      ("none", "missing-function", "unsupported-shader", "unsupported-format", "crash", "assert", "other")),
        triage_choice(stop, "stop.reason", ("guest-exit", "quit-requested", "runtime-stop", "crash", "unclean-unknown", "other")),
    )
    if (outcome[0] == "clean") != (outcome[2] == "none"):
        raise ValueError("contradictory run outcome: a clean exit must have stop.kind 'none', and only a clean exit may")
    if not report["coverage"]["milestones"] and outcome[1] != "unknown":
        raise ValueError("report contains a recorded stage with coverage.milestones off")
    if "functions" not in report["missing"]:
        raise ValueError("report field 'missing.functions' is required")
    functions = Counter()
    for entry in diagnostic_entries(report, "missing", "functions"):
        library = triage_text(entry, "missing.functions.library", r"[A-Za-z0-9_.-]{1,64}", nullable=True)
        name = triage_text(entry, "missing.functions.name", r"[A-Za-z0-9_.$]{1,128}")
        functions[library, name] += triage_count(entry.get("calls"), "missing.functions.calls", minimum=1)
    omitted = triage_count(report["truncated"].get("functions"), "truncated.functions")
    if not report["coverage"]["missing"]:
        if functions or omitted:
            raise ValueError("report contains missing function data with coverage.missing off")
        coverage = "not_collected"
    elif omitted or run["recovered"] or run["incomplete"]:
        coverage = "partial"
    else:
        coverage = "complete"
    rz = run.get("redZone")
    red_zone = None
    if validate_red_zone:
        if isinstance(rz, dict):
            values = []
            for key in ("leaves", "unframed", "imagesWithoutBounds"):
                parsed = red_zone_count(rz.get(key))
                if parsed is None:
                    raise ValueError(f"invalid report field 'run.redZone.{key}'")
                values.append(parsed)
            red_zone = tuple(values)
        elif rz is not None:
            raise ValueError("invalid report field 'run.redZone'")
    return run_id, identity, (outcome, coverage, run["recovered"], run["incomplete"], functions, red_zone)


def summarize_group(identity, records):
    outcomes = Counter()
    coverage = dict.fromkeys(("complete", "complete_without_observations", "partial", "not_collected"), 0)
    calls = Counter()
    runs_by_function = Counter()
    recovered = incomplete = 0
    for outcome, status, was_recovered, was_incomplete, functions, _ in records:
        outcomes[outcome] += 1
        coverage[status] += 1
        if status == "complete" and not functions:
            coverage["complete_without_observations"] += 1
        calls.update(functions)
        runs_by_function.update(functions.keys())
        recovered += was_recovered
        incomplete += was_incomplete

    title_id, content_version, commit, release, modified = identity
    return {
        "title_id": title_id, "content_version": content_version,
        "build_commit": commit, "build_release": release, "build_modified": modified,
        "runs": len(records), "recovered_runs": recovered, "incomplete_runs": incomplete,
        "outcomes": [
            {"exit": exit_kind, "stage": stage, "stop_kind": kind, "stop_reason": reason, "runs": count}
            for (exit_kind, stage, kind, reason), count in sorted(outcomes.items())
        ],
        "missing_function_coverage": coverage,
        "missing_functions": [
            {"library": library, "name": name, "observed_calls": calls[library, name], "runs": runs_by_function[library, name]}
            for library, name in sorted(calls, key=lambda key: (key[0] or "", key[1]))
        ],
    }


def read_report(path):
    return json.loads(path.read_text(encoding="utf-8-sig"), object_pairs_hook=unique_json_object)


def read_named_report(path):
    try:
        return read_report(path)
    except (ValueError, RecursionError) as error:
        raise ValueError(f"{path}: {error}") from error


def triage(paths):
    seen = {}
    groups = defaultdict(list)
    for index, path in enumerate(paths, 1):
        try:
            report = read_report(path)
        except (OSError, UnicodeError) as error:
            raise ValueError(f"report {index}: could not read the input as UTF-8") from error
        except (ValueError, RecursionError) as error:
            raise ValueError(f"report {index}: invalid JSON") from error
        try:
            run_id, identity, record = triage_record(report)
        except ValueError as error:
            raise ValueError(f"report {index}: {error}") from error
        previous = seen.get(run_id)
        if previous is not None:
            if previous != (identity, record):
                raise ValueError(f"report {index}: conflicting evidence for an already seen run ID")
            continue
        seen[run_id] = (identity, record)
        groups[identity].append(record)
    result = {
        "format": "anyps5-run-triage", "version": 1,
        "input_reports": len(paths), "unique_runs": len(seen), "duplicate_reports": len(paths) - len(seen),
        "groups": [summarize_group(identity, groups[identity])
                   for identity in sorted(groups, key=lambda key: tuple(map(str, key)))],
    }
    red_zone_gaps = []
    for identity in sorted(groups, key=lambda key: tuple(map(str, key))):
        counts = Counter(record[5] for record in groups[identity]
                         if record[5] is not None and (record[5][1] > 0 or record[5][2] > 0))
        for (leaves, unframed, missing_bounds), runs in sorted(counts.items()):
            red_zone_gaps.append({
                "title_id": identity[0], "content_version": identity[1],
                "build_commit": identity[2], "build_release": identity[3], "build_modified": identity[4],
                "leaves": leaves, "unframed": unframed, "images_without_bounds": missing_bounds,
                "runs": runs,
            })
    if red_zone_gaps:
        result["red_zone_gaps"] = red_zone_gaps
    return result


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
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="Print a readable summary of a local AnyPS5 run report.")
    parser.add_argument("--triage", action="store_true", help="summarize multiple reports as JSON")
    parser.add_argument("--recipe", type=Path, help="optional path to companion anyps5-recipe.json")
    parser.add_argument("report", type=Path, nargs="+", help="path to anyps5-report.json")
    args = parser.parse_args()
    if args.triage and args.recipe is not None:
        parser.error("--recipe cannot be combined with --triage")
    if not args.triage and len(args.report) != 1:
        parser.error("multiple report paths require --triage")
    try:
        if hasattr(sys.stdout, "reconfigure"):
            sys.stdout.reconfigure(encoding="utf-8")
        if args.triage:
            write_stdout(json.dumps(triage(args.report), indent=2) + "\n")
        else:
            recipe = read_named_report(args.recipe) if args.recipe is not None else None
            write_stdout(render(read_named_report(args.report[0]), recipe=recipe) + "\n")
    except (OSError, UnicodeError, json.JSONDecodeError, ValueError, TypeError, AttributeError, KeyError, RecursionError) as error:
        print(f"run_report_summary: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
