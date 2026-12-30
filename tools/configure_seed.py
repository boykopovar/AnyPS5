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

CHECK = re.compile(r"^//(Have (include|includes|function|symbol|library|variable|correct prototype) |Test |Result of (TRY_COMPILE|TRY_RUN|try_run\(\)|TEST_BIG_ENDIAN|check_)|CHECK_TYPE_SIZE: )")
ENTRY = re.compile(r"^([^:][^:=]*)(?::([^=]*))?=(.*)$")
QUOTED_ENTRY = re.compile(r'^"(.*?)":([^"=]*)=(.*)$')
QUOTED_DELIMITER = re.compile(r'":[A-Z]+=')
QUOTED_UNTYPED_ENTRY = re.compile(r'^"([^":]*)"=')


def cache_entry(line, help_text, found):
    if help_text.startswith("Test "):
        name = help_text[5:]
        key = f'"{name}"' if ":" in name or name.startswith("//") else name
        prefix = key + ":INTERNAL="
        if line.startswith(prefix):
            return name, "INTERNAL", line[len(prefix):]

    if line.startswith('"'):
        key, _, tail = line.rpartition('":')
        if key:
            key = key[1:]
        else:
            key, _, tail = line.partition(":")
        if key in found and help_text in ("", found[key][1]) and "=" in tail:
            kind, _, value = tail.partition("=")
            return key, kind, value
        if untyped := QUOTED_UNTYPED_ENTRY.match(line):
            return untyped[1], None, ""
        if quoted := QUOTED_ENTRY.match(line):
            return quoted.groups() if len(QUOTED_DELIMITER.findall(line)) <= 1 else None

    if match := ENTRY.match(line):
        name, kind, value = match.groups()
        if kind is None and help_text and not help_text.startswith("Test "):
            key, _, tail = line.partition(":")
            if tail.startswith("INTERNAL="):
                return key, "INTERNAL", tail.removeprefix("INTERNAL=")
        return name, kind, value


def checks(cache, *, for_seed=True):
    cache = Path(cache)
    if not stat.S_ISREG(cache.stat().st_mode):
        raise OSError("configure cache must be a regular file")
    found, doc = {}, []
    with cache.open(encoding="utf-8-sig", newline="\n") as source:
        for line_number, raw in enumerate(source, 1):
            if "\0" in raw:
                raise UnicodeError(f"{cache}:{line_number}: NUL byte in configure cache")
            line = raw.removesuffix("\n").removesuffix("\r")
            if not doc:
                line = line.lstrip(" \t\r")
                if line.startswith("#"):
                    continue
            if line.startswith("//"):
                doc.append(line)
                continue
            help_text = ""
            if doc and CHECK.match(doc[0]):
                help_text = "".join("\n" + part[4:] if part.startswith("//\\n") else part[2:] for part in doc)
            if entry := cache_entry(line, help_text, found):
                name, kind, value = entry
                if kind == "INTERNAL" and help_text:
                    value = value.rstrip(" \t\r") or value
                    if len(value) >= 2 and value[0] == value[-1] == "'":
                        value = value[1:-1]
                    found[name] = (value, help_text)
                else:
                    found.pop(name, None)
            doc = []
    architecture_sizes = {name for name, (value, doc) in found.items()
                          if value == "0" and doc.startswith("CHECK_TYPE_SIZE: ")}
    if for_seed and architecture_sizes:
        return {name: entry for name, entry in found.items()
                if name not in architecture_sizes and not entry[1].startswith("Result of TRY_COMPILE")}
    return found


def quote(value):
    value = value.replace("\\", "\\\\").replace('"', '\\"')
    return '"' + value.replace("$", "\\$").replace("@", "\\@").replace("\r", "\\r") + '"'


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
    found = {name: entry for name, entry in results.items()
             if (not include or any(fnmatch.fnmatchcase(name, pattern) for pattern in include))
             and not any(fnmatch.fnmatchcase(name, pattern) for pattern in exclude)}
    for name in results.keys() - found.keys():
        guard = f"HAVE_{name}"
        if (guard in found and results[name][1].startswith("CHECK_TYPE_SIZE: ")
                and found[guard][1].startswith("Result of TRY_COMPILE")):
            del found[guard]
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
    parser.add_argument("--stdout", action="store_true", help="write CMake seed text to stdout instead of a file")
    args = parser.parse_args(argv)
    if args.stdout == (args.seed is not None):
        parser.error("provide either a seed file or --stdout")
    if args.stdout:
        try:
            results = checks(Path(args.cache))
        except (OSError, UnicodeError) as error:
            parser.error(f"{args.cache}: {error}")
        if hasattr(sys.stdout, "reconfigure"):
            sys.stdout.reconfigure(newline="\n")
        write_stdout(render(selected(results, args.include, args.exclude)))
        return 0
    cache, seed = Path(args.cache), Path(args.seed)
    try:
        same_seed = os.path.realpath(cache) == os.path.realpath(seed) or (cache.exists() and seed.exists() and cache.samefile(seed))
    except OSError as error:
        parser.error(str(error))
    if same_seed:
        parser.error("seed output would overwrite the input cache")
    try:
        results = checks(cache)
    except (OSError, UnicodeError) as error:
        parser.error(f"{cache}: {error}")
    found = selected(results, args.include, args.exclude)
    try:
        write_seed(seed, render(found))
    except OSError as error:
        parser.error(f"{seed}: {error}")
    write_stdout(f"{len(found)} check results\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
