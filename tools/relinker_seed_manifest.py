import argparse
import errno
import hashlib
import io
import json
import os
import sys
from pathlib import Path


def describe(path):
    if path.is_symlink() or not path.is_file():
        raise ValueError(f"corpus entry is not a regular file: {path}")
    digest = hashlib.sha256()
    size, selector = 0, None
    with path.open("rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            if size == 0:
                selector = block[0]
            digest.update(block)
            size += len(block)
    return {"name": path.name, "selector": selector, "size": size, "sha256": digest.hexdigest()}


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
    parser = argparse.ArgumentParser(description="Describe the files of a flat relinker fuzz corpus as JSON")
    parser.add_argument("corpus", type=Path)
    args = parser.parse_args(argv)
    try:
        seeds = [describe(path) for path in sorted(args.corpus.iterdir(), key=lambda path: path.name)]
    except (OSError, ValueError) as error:
        parser.error(str(error))
    write_stdout(json.dumps({"seeds": seeds}, sort_keys=True) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
