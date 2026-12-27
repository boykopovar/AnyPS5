import argparse
import errno
import fnmatch
import io
import os
import re
import secrets
import stat
import sys
from pathlib import Path

CHECK = re.compile(r"^//(Have (include|includes|function|symbol|library|variable) |Test |Result of (TRY_COMPILE|TRY_RUN|try_run\(\)|TEST_BIG_ENDIAN|check_)|CHECK_TYPE_SIZE: )")
ENTRY = re.compile(r"^([^#:][^:]*):([A-Z]+)=(.*)$")
QUOTED_ENTRY = re.compile(r'^"(.*)":([A-Z]+)=(.*)$')
QUOTED_DELIMITER = re.compile(r'":[A-Z]+=')


def checks(cache, *, for_seed=True):
    cache = Path(cache)
    if not stat.S_ISREG(cache.stat().st_mode):
        raise OSError("configure cache must be a regular file")
    found, doc = {}, []
    with cache.open(encoding="utf-8-sig") as source:
        for raw in source:
            line = raw.removesuffix("\n")
            if line.startswith("//"):
                doc.append(line)
                continue
            quoted = QUOTED_ENTRY.match(line)
            match = (None if len(QUOTED_DELIMITER.findall(line)) > 1 else quoted) if quoted else ENTRY.match(line)
            if match:
                name, kind, value = match.groups()
                if kind == "INTERNAL" and doc and CHECK.match(doc[0]):
                    help_text = "".join("\n" + line[4:] if line.startswith("//\\n") else line[2:] for line in doc)
                    if len(value) >= 2 and value[0] == value[-1] == "'":
                        value = value[1:-1]
                    found[name] = (value, help_text)
                else:
                    found.pop(name, None)
            doc = []
    return seedable(found) if for_seed else found


def seedable(results):
    architecture_sizes = {name for name, (value, doc) in results.items()
                          if value == "0" and doc.startswith("CHECK_TYPE_SIZE: ")}
    if architecture_sizes:
        return {name: entry for name, entry in results.items()
                if name not in architecture_sizes and not entry[1].startswith("Result of TRY_COMPILE")}
    return results


def quote(value):
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"').replace("$", "\\$") + '"'


def write_seed(path, text):
    destination = Path(os.path.realpath(path))
    try:
        metadata = destination.stat()
    except FileNotFoundError:
        metadata = None
    if metadata is not None and not stat.S_ISREG(metadata.st_mode):
        raise OSError(f"Seed output must be a regular file: {path}")
    if metadata is not None and os.name == "nt" and metadata.st_file_attributes & stat.FILE_ATTRIBUTE_READONLY:
        raise PermissionError(f"Seed output is read-only: {path}")
    destination.parent.mkdir(parents=True, exist_ok=True)
    temporary = None
    try:
        candidate = destination.parent / (".configure-seed-" + secrets.token_hex(16))
        with candidate.open("x", encoding="utf-8", newline="\n") as output:
            temporary = candidate
            if metadata is not None:
                temporary.chmod(stat.S_IMODE(metadata.st_mode))
            output.write(text)
        os.replace(temporary, destination)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


def selected(results, include, exclude):
    return {name: entry for name, entry in results.items()
            if (not include or any(fnmatch.fnmatchcase(name, pattern) for pattern in include))
            and not any(fnmatch.fnmatchcase(name, pattern) for pattern in exclude)}


def omission_reasons(results, include, exclude):
    architecture_sizes = {name for name, (value, doc) in results.items()
                          if value == "0" and doc.startswith("CHECK_TYPE_SIZE: ")}
    reasons = {}
    if architecture_sizes:
        for name, (_, doc) in results.items():
            if name in architecture_sizes:
                reasons[name] = "architecture-dependent type-size result"
            elif doc.startswith("Result of TRY_COMPILE"):
                reasons[name] = "TRY_COMPILE result omitted because architecture-dependent sizes are not reusable"
    for name in sorted(results.keys() - reasons.keys()):
        if any(fnmatch.fnmatchcase(name, pattern) for pattern in exclude):
            reasons[name] = "matched an --exclude pattern"
        elif include and not any(fnmatch.fnmatchcase(name, pattern) for pattern in include):
            reasons[name] = "matched no --include pattern"
    return reasons


def prepare_seed(cache, include, exclude, explain):
    results = checks(cache, for_seed=not explain)
    reasons = omission_reasons(results, include, exclude) if explain else {}
    if explain:
        results = seedable(results)
    found = selected(results, include, exclude)
    for name, (_, doc) in results.items():
        if doc.startswith("CHECK_TYPE_SIZE: ") and name not in found:
            guard = f"HAVE_{name}"
            if guard in found and found[guard][1].startswith("Result of TRY_COMPILE"):
                found.pop(guard)
                reasons[guard] = f"matching type-size result {name} was omitted"
    for name, reason in sorted(reasons.items()):
        print(f"omitted {name}: {reason}", file=sys.stderr)
    return found


def render(found):
    return "".join(f"set({quote(name)} {quote(value)} CACHE INTERNAL {quote(doc)})\n"
                   for name, (value, doc) in sorted(found.items()))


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


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="Write the configure check results of a CMake cache as an initial cache file")
    parser.add_argument("cache", help="CMakeCache.txt of a configured tree")
    parser.add_argument("seed", nargs="?", help="file to pass to cmake -C")
    parser.add_argument("--include", action="append", default=[], metavar="GLOB",
                        help="seed matching check names only; repeat to include several patterns")
    parser.add_argument("--exclude", action="append", default=[], metavar="GLOB",
                        help="omit matching check names after inclusion; patterns are case-sensitive")
    parser.add_argument("--explain-omitted", action="store_true",
                        help="write reasons for omitted check names to stderr")
    parser.add_argument("--stdout", action="store_true", help="write CMake seed text to stdout instead of a file")
    args = parser.parse_args(argv)
    if args.stdout == (args.seed is not None):
        parser.error("provide either a seed file or --stdout")
    if args.stdout:
        try:
            found = prepare_seed(Path(args.cache), args.include, args.exclude, args.explain_omitted)
        except (OSError, UnicodeDecodeError) as error:
            parser.error(f"{args.cache}: {error}")
        if hasattr(sys.stdout, "reconfigure"):
            sys.stdout.reconfigure(newline="\n")
        write_stdout(render(found))
        return 0
    cache, seed = Path(args.cache), Path(args.seed)
    try:
        same_seed = os.path.realpath(cache) == os.path.realpath(seed) or (cache.exists() and seed.exists() and cache.samefile(seed))
    except OSError as error:
        parser.error(str(error))
    if same_seed:
        parser.error("seed output would overwrite the input cache")
    try:
        found = prepare_seed(cache, args.include, args.exclude, args.explain_omitted)
    except (OSError, UnicodeDecodeError) as error:
        parser.error(f"{cache}: {error}")
    try:
        write_seed(seed, render(found))
    except OSError as error:
        parser.error(f"{seed}: {error}")
    write_stdout(f"{len(found)} check results\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
