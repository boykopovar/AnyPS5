import argparse
import errno
import os
import stat
import sys
from pathlib import Path

from configure_seed import checks, render, selected


def write_stdout(text):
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
    parser = argparse.ArgumentParser(description="Check a configure seed against its source CMake cache without writing")
    parser.add_argument("cache", type=Path)
    parser.add_argument("seed", type=Path)
    parser.add_argument("--include", action="append", default=[], metavar="GLOB",
                        help="select matching check names only; repeat the patterns used to generate the seed")
    parser.add_argument("--exclude", action="append", default=[], metavar="GLOB",
                        help="omit matching names after inclusion; repeat generator patterns; exclusions win")
    args = parser.parse_args(argv)
    try:
        found = selected(checks(args.cache), args.include, args.exclude)
    except UnicodeError as error:
        parser.error(f"{args.cache}: {error}")
    except OSError as error:
        parser.error(f"{args.cache}: {error}")
    try:
        expected = render(found).encode("utf-8")
        try:
            if not stat.S_ISREG(args.seed.stat().st_mode):
                raise ValueError(f"{args.seed}: configure seed must be a regular file")
            actual = args.seed.read_bytes()
        except FileNotFoundError:
            write_stdout(f"missing seed: {args.seed}\n")
            return 1
    except (OSError, UnicodeError, ValueError) as error:
        parser.error(str(error))
    if actual != expected:
        write_stdout(f"stale seed: {args.seed}\n")
        return 1
    write_stdout(f"{len(found)} check results match\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
