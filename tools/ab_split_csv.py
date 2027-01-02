import argparse
import csv
import errno
import io
import os
from pathlib import Path
import sys

import ab_split
from performance_csv import safe_cell

COLUMNS = ("config", "phases", "metric", "a", "b", "change", "change_pct",
           "noise_mean", "noise_se", "noise_sd", "noise_n")
PHASE_COLUMNS = ("config", "arm", "phase_index", "begin_present", "settled_present", "end_present",
                 "clean_present_reports", "clean_gputime_reports", "clean_draw_reports", "clean_syncwait_reports",
                 "metric", "value")


def render(result, spreadsheet_safe=False, phase_rows=False):
    cell = safe_cell if spreadsheet_safe else lambda value: value
    output = io.StringIO(newline="")
    columns = PHASE_COLUMNS if phase_rows else COLUMNS
    writer = csv.DictWriter(output, fieldnames=columns,
                            quoting=csv.QUOTE_NONNUMERIC if spreadsheet_safe else csv.QUOTE_MINIMAL)
    writer.writeheader()
    if phase_rows:
        metrics = list(dict.fromkeys(name for phase in result["phases"] for name in phase["metrics"]))
        for phase in result["phases"]:
            phase_metrics = metrics or [""]
            for name in phase_metrics:
                writer.writerow({"config": cell(result["config"]), "arm": cell(phase["kind"]),
                                 "phase_index": phase["index"], "begin_present": phase["begin_present"],
                                 "settled_present": phase["settled_present"], "end_present": phase["end_present"],
                                 **{f"clean_{key}_reports": phase["clean_reports"][key]
                                    for key in ("present", "gputime", "draw", "syncwait")},
                                 "metric": cell(name) if name else "", "value": phase["metrics"].get(name)})
        return output.getvalue()
    for metric in result["metrics"]:
        row = {key: metric[key] for key in ("a", "b", "change", "change_pct")}
        row.update(metric=cell(metric["metric"]), config=cell(result["config"]), phases=len(result["phases"]))
        noise = metric["noise"] or {}
        row.update({"noise_" + key: noise.get(key) for key in ("mean", "se", "sd", "n")})
        writer.writerow(row)
    return output.getvalue()


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace", newline="")
    parser = argparse.ArgumentParser(description="Export the existing in-run A/B comparison as CSV")
    parser.add_argument("log", type=Path)
    parser.add_argument("--program", action="append", type=ab_split.program_key, default=[])
    parser.add_argument("--class", dest="classes", action="append", default=[])
    parser.add_argument("--spreadsheet-safe", action="store_true",
                        help="opt-in tab prefix changes text cells; spreadsheet behavior varies and save/reopen not guaranteed")
    parser.add_argument("--phases", action="store_true", help="export one row per phase and metric instead of aggregate comparisons")
    args = parser.parse_args(argv)
    try:
        with ab_split.open_log(args.log) as lines:
            try:
                result = ab_split.split(lines, args.program, args.classes)
            except ValueError as error:
                raise ValueError(f"{args.log}: {error}") from error
            text = render(result, args.spreadsheet_safe, args.phases)
    except (OSError, ValueError, OverflowError) as error:
        parser.error(str(error))
    try:
        sys.stdout.write(text)
        sys.stdout.flush()
    except OSError as error:
        if not (isinstance(error, BrokenPipeError) or (sys.platform == "win32" and error.errno == errno.EINVAL)):
            parser.error(str(error))
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            os.dup2(devnull, sys.stdout.fileno())
        except (AttributeError, OSError, ValueError):
            pass
        finally:
            os.close(devnull)
    return 0


if __name__ == "__main__":
    sys.exit(main())
