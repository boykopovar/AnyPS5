import argparse
import errno
import importlib
import inspect
import io
import os
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TESTS = ROOT / "core" / "relinker" / "relinker" / "tests"
BUILDERS = ("fixture", "image", "make_image", "tls_image", "padded_image", "executable_image",
            "empty_tls_image", "make_eof_segment_prefix_image")
SELECTORS = (0, 1, 2, 4)


def without_arguments(function):
    for parameter in inspect.signature(function).parameters.values():
        variadic = parameter.kind in (parameter.VAR_POSITIONAL, parameter.VAR_KEYWORD)
        if not variadic and parameter.default is inspect.Parameter.empty:
            return False
    return True


def images():
    sys.path.insert(0, str(TESTS))
    for path in sorted(TESTS.glob("test_*.py")):
        try:
            module = importlib.import_module(path.stem)
        except Exception as error:
            print(f"warning: no seeds from {path.name}: it cannot be imported: {error}", file=sys.stderr)
            continue
        for name in BUILDERS:
            function = getattr(module, name, None)
            if not callable(function) or not without_arguments(function):
                continue
            try:
                data = function()
            except Exception as error:
                print(f"warning: no seed from {path.stem}.{name}: {error}", file=sys.stderr)
                continue
            if isinstance(data, (bytes, bytearray)) and len(data) >= 64:
                yield f"{path.stem}-{name}", bytes(data)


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
    parser = argparse.ArgumentParser(description="Write relinker test fixtures as relinker_conversion_fuzzer seeds")
    parser.add_argument("output", type=Path)
    parser.add_argument("--all-configurations", action="store_true", help="cover every distinct fuzzer selector configuration")
    arguments = parser.parse_args(argv)
    selectors = SELECTORS
    if arguments.all_configurations:
        configurations = {}
        for selector in range(256):
            configurations.setdefault((selector % 3, bool(selector & 4), (selector >> 3) % 3), selector)
        selectors = tuple(configurations.values())
    if arguments.output.is_file():
        parser.error(f"{arguments.output} is an existing file, not a directory")
    try:
        arguments.output.mkdir(parents=True, exist_ok=True)
    except OSError as error:
        parser.error(str(error))
    count = 0
    try:
        for name, data in images():
            for selector in selectors:
                with tempfile.TemporaryDirectory(dir=arguments.output) as temporary:
                    seed = Path(temporary) / "seed"
                    seed.write_bytes(bytes([selector]) + data)
                    seed.replace(arguments.output / f"{name}-{selector}")
                count += 1
    except OSError as error:
        parser.error(str(error))
    write_stdout(f"{count} seeds written to {arguments.output}\n")
    return 0


if __name__ == "__main__":
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    sys.exit(main())
