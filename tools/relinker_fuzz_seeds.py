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
MODULE_BUILDERS = ("args_module", "no_relocation_module", "host_module", "libc_module", "lifecycle_module",
                   "provider", "guest_provider", "spinning_provider", "guest_image", "guest_with_tls",
                   "build_guest_module", "ps5_module", "sce_module", "module_with_relative_relocation")
SELECTORS = (0, 1, 2, 4)


def without_arguments(function):
    for parameter in inspect.signature(function).parameters.values():
        variadic = parameter.kind in (parameter.VAR_POSITIONAL, parameter.VAR_KEYWORD)
        if not variadic and parameter.default is inspect.Parameter.empty:
            return False
    return True


def images(builders=BUILDERS):
    sys.path.insert(0, str(TESTS))
    for path in sorted(TESTS.glob("test_*.py")):
        try:
            module = importlib.import_module(path.stem)
        except Exception as error:
            print(f"warning: no seeds from {path.name}: it cannot be imported: {error}", file=sys.stderr)
            continue
        for name in builders:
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


def conversion_configuration(selector):
    return selector % 3, bool(selector & 4), (selector >> 3) % 3


def guest_module_configuration(selector):
    return selector % 3, bool(selector & 4), bool(selector & 8), bool(selector & 16)


def configurations(configuration):
    selectors = {}
    for selector in range(256):
        selectors.setdefault(configuration(selector), selector)
    return tuple(selectors.values())


def selected_seeds(builders, selectors):
    for name, data in images(builders):
        for selector in selectors:
            yield f"{name}-{selector}", bytes([selector]) + data


def self_seeds():
    sys.path.insert(0, str(TESTS))
    from test_self_input import unwrap_self, wrap
    for name, data in images(BUILDERS + MODULE_BUILDERS):
        for magic in (unwrap_self.SELF_MAGIC, unwrap_self.SELF_MAGIC_KERNEL):
            yield f"{name}-{magic:08x}", bytes(wrap(data, magic))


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
    parser = argparse.ArgumentParser(description="Write relinker test fixtures as seeds of a relinker fuzzer")
    parser.add_argument("output", type=Path)
    parser.add_argument("--fuzzer", choices=("conversion", "guest-module", "self-reader"), default="conversion",
                        help="fuzzer that reads the seeds; default: conversion")
    parser.add_argument("--all-configurations", action="store_true", help="cover every distinct fuzzer selector configuration")
    arguments = parser.parse_args(argv)
    if arguments.fuzzer == "self-reader":
        if arguments.all_configurations:
            parser.error("--all-configurations: self-reader seeds have no selector")
        seeds = self_seeds()
    else:
        guest = arguments.fuzzer == "guest-module"
        configuration = guest_module_configuration if guest else conversion_configuration
        seeds = selected_seeds(MODULE_BUILDERS if guest else BUILDERS,
                               configurations(configuration) if arguments.all_configurations else SELECTORS)
    if arguments.output.is_file():
        parser.error(f"{arguments.output} is an existing file, not a directory")
    try:
        arguments.output.mkdir(parents=True, exist_ok=True)
    except OSError as error:
        parser.error(str(error))
    count = 0
    try:
        for name, data in seeds:
            with tempfile.TemporaryDirectory(dir=arguments.output) as temporary:
                seed = Path(temporary) / "seed"
                seed.write_bytes(data)
                seed.replace(arguments.output / name)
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
