import argparse
import errno
import json
import os
import sys
from pathlib import Path

from configure_seed import checks, selected


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="Compare recognized configure checks in two CMake caches without writing")
    parser.add_argument("baseline", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--include", action="append", default=[], metavar="GLOB",
                        help="compare matching check names only; repeat to include several patterns")
    parser.add_argument("--exclude", action="append", default=[], metavar="GLOB",
                        help="omit matching check names after inclusion; patterns are case-sensitive")
    parser.add_argument("--values-only", action="store_true",
                        help="ignore CMake help text changes when comparing check results")
    args = parser.parse_args(argv)
    def load(path):
        try:
            return checks(path, for_seed=False)
        except (OSError, ValueError) as error:
            parser.error(f"{path}: {error}")
    before = selected(load(args.baseline), args.include, args.exclude)
    after = selected(load(args.candidate), args.include, args.exclude)
    def record(value):
        return {"value": value[0], "help": value[1]}
    added = [{"name": name, **record(after[name])} for name in sorted(after.keys() - before.keys())]
    removed = [{"name": name, **record(before[name])} for name in sorted(before.keys() - after.keys())]
    changed = [{"name": name, "before": record(before[name]), "after": record(after[name])}
               for name in sorted(before.keys() & after.keys())
               if (before[name][0] != after[name][0] if args.values_only else before[name] != after[name])]
    output = json.dumps({"added": added, "removed": removed, "changed": changed}, ensure_ascii=False, indent=2)
    try:
        print(output)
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
    return int(bool(added or removed or changed))


if __name__ == "__main__":
    sys.exit(main())
