"""Inspect local AnyPS5 reports and optional native recipe/pad pairs without launching a title."""

import argparse
import errno
import gzip
import hashlib
import io
import json
import os
import re
import subprocess
import sys
import zlib
from collections import defaultdict
from pathlib import Path

from run_report_summary import triage_record, unique_json_object


def read_capture(path):
    with path.open("rb") as stream:
        source = gzip.GzipFile(fileobj=stream) if stream.peek(2)[:2] == b"\x1f\x8b" else stream
        data = source.read(4194305)
    if len(data) > 4194304:
        raise ValueError("input exceeds 4 MiB")
    return data


def document(data):
    value = json.loads(data.decode("utf-8-sig"), object_pairs_hook=unique_json_object)
    if not isinstance(value, dict):
        raise ValueError("expected an object")
    return value


def investigation_recipe(recipe, run, commit):
    if (recipe.get("format") != "anyps5-recipe" or type(recipe.get("version")) is not int
            or recipe["version"] != 1 or recipe["run"]["id"] != run or recipe["anyps5"]["commit"] != commit):
        raise ValueError("unsupported recipe or mismatched run/build")
    controls = recipe["input"]
    for name in ("live", "keyboardIgnored", "recordingTruncated"):
        if type(controls[name]) is not bool:
            raise ValueError("invalid input flag")
    for key in ("argv", "configFiles"):
        if not isinstance(recipe[key], list) or not all(isinstance(x, str) for x in recipe[key]):
            raise ValueError("invalid recipe list")
    env = recipe["environment"]
    if not isinstance(env, dict) or not all(isinstance(x, str) for x in env.values()):
        raise ValueError("invalid recipe environment")
    if controls["recording"] not in (None, "anyps5-pad.txt"):
        raise ValueError("unexpected recording name")
    for key in ("script", "replay", "record"):
        if controls[key] is not None and not isinstance(controls[key], str):
            raise ValueError("invalid input name")
    loop = controls["scriptLoopMs"]
    if loop is not None and (type(loop) is not int or loop < 0):
        raise ValueError("invalid loop duration")
    return controls


def observation(paths):
    raw = read_capture(paths[0])
    report = document(raw)
    run, identity, record = triage_record(report, validate_red_zone=False)
    title, version, commit, _, modified = identity
    outcome, coverage, recovered, incomplete, functions, *_ = record
    exit_kind, stage, stop_kind, stop_reason = outcome
    exit_code = report["run"].get("exitCode")
    if exit_code is not None and (type(exit_code) is not int or not -2147483648 <= exit_code <= 4294967295):
        raise ValueError("invalid report field 'run.exitCode'")
    system = report["system"]
    host = system.get("os")
    if host not in ("linux", "windows", "macos"):
        host = None
    public = dict(report_sha256=hashlib.sha256(raw).hexdigest(), title=title, version=version,
                  commit=commit, modified=modified, host=host, stage=stage, exit=exit_kind,
                  exit_code=exit_code, stop=stop_kind, stop_reason=stop_reason,
                  coverage=coverage, partial=bool(recovered or incomplete),
                  recording="no-recipe")
    private = {"system": system}
    if len(paths) > 1:
        recipe = document(read_capture(paths[1]))
        controls = investigation_recipe(recipe, run, commit)
        private.update({key: recipe[key] for key in ("argv", "configFiles", "environment", "input")})
        public["recording"] = "missing" if controls["recording"] else "not-recorded"
        if len(paths) == 3:
            if not controls["recording"]:
                raise ValueError("recipe did not record pad input")
            pad = read_capture(paths[2])
            if not pad:
                raise ValueError("empty recording")
            public["pad_sha256"] = hashlib.sha256(pad).hexdigest()
            public["recording"] = "supplied"
        if controls["recordingTruncated"]:
            public["recording"] = "truncated"
    return run, public, private, functions


def report_matrix(inputs):
    seen = {}
    evidence = defaultdict(list)
    results = []
    contexts = []
    for index, paths in enumerate(inputs, 1):
        if not 1 <= len(paths) <= 3:
            raise ValueError("use REPORT [RECIPE [PAD]]")
        run, row, context, functions = observation(paths)
        if run in seen:
            if seen[run] != (row, context):
                raise ValueError("different evidence supplied for the same run")
            continue
        seen[run] = row, context
        results.append(dict(row, input=index))
        contexts.append(context)
        for key in functions:
            evidence[key].append((index, row["title"]))
    groups = [dict(library=lib, function=name, inputs=[i for i, _ in runs],
                   titles=len({title for _, title in runs if title}), observations=len(runs))
              for (lib, name), runs in evidence.items()]
    groups.sort(key=lambda x: (-x["titles"], -x["observations"], x["library"] or "", x["function"]))
    output = dict(format="anyps5-investigation", version=1, runs=results, duplicates=len(inputs) - len(results),
                  missing_calls=groups, omitted=["paths", "run IDs", "arguments", "settings", "raw input", "messages"],
                  limitations=["Review before sharing. Filtering cannot guarantee privacy.",
                               "Missing calls need not cause stops. No playability rating.",
                               "Verify scene and recording provenance manually. No commands were run from these files."])
    if len(results) == 2:
        a, b = results
        x, y = contexts
        output["changed_fields"] = sorted(k for k in x.keys() | y.keys() if x.get(k) != y.get(k))
        output["changed_fields"] += [k for k in ("title", "version", "host", "recording", "pad_sha256")
                                     if a.get(k) != b.get(k)]
        reasons = list(output["changed_fields"])
        if (a["stop_reason"] == "quit-requested") != (b["stop_reason"] == "quit-requested"):
            reasons.append("host requested quit in only one run")
        for row in results:
            if (not all(row[k] for k in ("title", "version", "host", "commit")) or row["modified"] is not False
                    or row["partial"] or row["stage"] == "unknown" or row["coverage"] != "complete"):
                reasons.append("unknown or incomplete run conditions")
            if row["recording"] != "supplied":
                reasons.append("missing or truncated input")
        if any("[redacted]" in json.dumps(v) for v in contexts):
            reasons.append("redacted comparison data")
        if any(v.get("configFiles") for v in contexts):
            reasons.append("config file contents unverified")
        output["comparison_limits"] = sorted(set(reasons))
        output["next_check"] = ("Recapture with matched settings and complete input." if reasons else
                                "Confirm identical scene and host before comparing outcomes.")
    return output


def regression_plan(output):
    if len(output["runs"]) != 2 or output["comparison_limits"]:
        raise ValueError("need two distinct runs without known comparison gaps")
    a, b = output["runs"]
    guest_codes = all(row.get("stop_reason") == "guest-exit" and row.get("exit_code") is not None
                      for row in (a, b))
    if (all(a.get(k) == b.get(k) for k in ("stage", "exit", "stop", "stop_reason"))
            and not (guest_codes and a["exit_code"] != b["exit_code"])):
        raise ValueError("no observed stage, exit or stop change")
    old, new = a["commit"], b["commit"]
    if old == new or any(not re.fullmatch("[0-9a-f]{40}", sha) for sha in (old, new)):
        raise ValueError("need distinct full commit IDs")
    subprocess.run(["git", "merge-base", "--is-ancestor", old, new], check=True, timeout=10)
    candidates = subprocess.check_output(["git", "rev-list", "--bisect", old + ".." + new],
                                         text=True, encoding="utf-8", timeout=10).splitlines()
    candidates = [c for c in candidates if c not in (old, new)]
    return dict(baseline=old, candidate=new, untested=candidates,
                action="Confirm endpoints twice in the same scene before testing the midpoint. No cause established." if candidates else
                       "No intermediate commit selected. Verify both endpoints.")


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
    parser.add_argument("--run", type=Path, nargs="+", action="append", required=True,
                        help="REPORT [RECIPE [PAD]], repeat in observation order")
    parser.add_argument("--plan", action="store_true", help="suggest one untested midpoint in the local Git repository")
    args = parser.parse_args()
    if len(args.run) > 32:
        parser.error("maximum 32 runs")
    try:
        output = report_matrix(args.run)
        if args.plan:
            output["plan"] = regression_plan(output)
        write_stdout(json.dumps(output, indent=2) + "\n")
    except (OSError, ValueError, TypeError, KeyError, AttributeError, RecursionError, EOFError,
            OverflowError, zlib.error, subprocess.SubprocessError):
        parser.error("invalid, mismatched or unreadable inputs, or no comparable local revision range")


if __name__ == "__main__":
    main()
