import argparse
import functools
import errno
import json
import ntpath
import os
import posixpath
import stat
import sys
from pathlib import Path

from check_compile import compilation_database


NINJA_LOG_HEADERS = {"# ninja log v5", "# ninja log v6", "# ninja log v7"}


def output_key(paths, directory, output):
    return paths.normcase(paths.normpath(paths.join(directory, output)))


def path_module(directory):
    return ntpath if ntpath.splitdrive(directory)[0] else posixpath


def latest_ninja_outputs(log, paths, build_directory):
    key = functools.lru_cache(maxsize=16384)(lambda output: output_key(paths, build_directory, output))
    if not stat.S_ISREG(log.stat().st_mode):
        raise ValueError(f"{log}: Ninja log must be a regular file")
    try:
        with log.open(encoding="utf-8-sig") as source:
            if source.readline().rstrip("\n") not in NINJA_LOG_HEADERS:
                raise ValueError(f"{log}: unsupported Ninja build log header")
            outputs = {}
            for line_number, line in enumerate(source, 2):
                try:
                    start, end, _, output, _ = line.rstrip("\n").split("\t")
                    start, end = int(start), int(end)
                    if not output or not 0 <= start <= end:
                        raise ValueError
                except ValueError:
                    raise ValueError(f"{log}:{line_number}: invalid Ninja build log record") from None
                outputs[key(output)] = {
                    "output": output, "duration_ms": end - start,
                }
    except UnicodeDecodeError as error:
        raise ValueError(f"{log}: {error}") from error
    return outputs


def add_ninja_timings(units, log, build_directory):
    directories = [directory for directory, _ in units]
    if build_directory is None:
        path_families = {path_module(directory) for directory in directories}
        if len(path_families) > 1:
            raise ValueError("compile directories mix Windows and POSIX paths; specify --ninja-build-dir")
        paths = next(iter(path_families), posixpath)
        try:
            build_directory = paths.commonpath(directories) if directories else "."
        except ValueError:
            raise ValueError("compile directories have no common root; specify --ninja-build-dir") from None
    else:
        paths = path_module(build_directory)
    log_family = paths is ntpath
    outputs = {(log_family, key): value for key, value in latest_ninja_outputs(log, paths, build_directory).items()}
    compile_outputs = set()
    actions_by_output = {}
    entries_without_output = 0
    for (directory, file), records in units.items():
        for record in records:
            output = record.get("output")
            if not output:
                entries_without_output += 1
                continue
            directory_paths = path_module(directory)
            key = (directory_paths is ntpath, output_key(directory_paths, directory, output))
            compile_outputs.add(key)
            command = ("arguments", tuple(record["arguments"])) if "arguments" in record else ("command", record["command"])
            action = output_key(paths, directory, file), command
            actions_by_output.setdefault(key, {}).setdefault(action, []).append({
                "directory": directory, "file": file, "record": record,
            })
            if key in outputs:
                record["ninja_duration_ms"] = outputs[key]["duration_ms"]
    matched = compile_outputs & outputs.keys()
    ambiguous_outputs = []
    for key in sorted(matched):
        actions = actions_by_output[key]
        if len(actions) > 1:
            records = []
            for action_records in actions.values():
                for action in action_records:
                    record = action["record"]
                    record["ninja_duration_scope"] = "output"
                    records.append({"directory": action["directory"], "file": action["file"], "record": dict(record)})
            ambiguous_outputs.append({
                "output": outputs[key]["output"],
                "duration_ms": outputs[key]["duration_ms"],
                "duration_scope": "output",
                "records": records,
            })
    return {
        "compile_outputs": len(compile_outputs),
        "matched_compile_outputs": len(matched),
        "entries_without_output": entries_without_output,
        "summed_compile_duration_ms": sum(outputs[key]["duration_ms"] for key in matched),
        "other_outputs": [outputs[key] for key in sorted(outputs.keys() - compile_outputs)],
        "ambiguous_outputs": ambiguous_outputs,
    }


def write_output(text):
    try:
        sys.stdout.write(text)
        sys.stdout.flush()
    except OSError as error:
        if not (isinstance(error, BrokenPipeError) or (sys.platform == "win32" and error.errno == errno.EINVAL)):
            raise
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            os.dup2(devnull, sys.stdout.fileno())
        except (AttributeError, OSError, ValueError):
            pass
        finally:
            os.close(devnull)


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="Group the raw records of a saved compilation database without invoking a compiler or build tool")
    parser.add_argument("database", type=Path)
    parser.add_argument("--ninja-log", type=Path, help="add timings from this saved Ninja build log")
    parser.add_argument("--ninja-build-dir", help="original Ninja working directory for relative log paths")
    args = parser.parse_args(argv)
    if args.ninja_build_dir is not None and args.ninja_log is None:
        parser.error("--ninja-build-dir requires --ninja-log")
    try:
        if not stat.S_ISREG(args.database.stat().st_mode):
            raise ValueError(f"{args.database}: compilation database must be a regular file")
        try:
            text = args.database.read_text(encoding="utf-8-sig")
        except UnicodeDecodeError as error:
            raise ValueError(f"{args.database}: {error}") from error
        try:
            entries = compilation_database(text, args.database)
        except ValueError as error:
            if str(error).startswith(f"{args.database}: "):
                raise
            raise ValueError(f"{args.database}: {error}") from error
        units = {}
        for index, item in enumerate(entries):
            record = {"arguments": item["arguments"]} if "arguments" in item else {"command": item["command"]}
            if "output" in item:
                if not isinstance(item["output"], str):
                    raise ValueError(f"{args.database}: entry {index}: output must be a string")
                record["output"] = item["output"]
            units.setdefault((item["directory"], item["file"]), []).append(record)
        timing = None
        if args.ninja_log is not None:
            timing = add_ninja_timings(units, args.ninja_log, args.ninja_build_dir)
    except (OSError, ValueError, RecursionError) as error:
        parser.error(str(error))
    report = {"entries": len(entries), "units": [
        {"directory": directory, "file": file, "variants": len(records), "records": records}
        for (directory, file), records in sorted(units.items())]}
    if timing is not None:
        report["ninja_timings"] = timing
    write_output(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
