import argparse
import contextlib
import errno
import io
import hashlib
import json
import os
import stat
import sys
from pathlib import Path, PurePosixPath

from package_headers import public_headers, resolved_path


def input_stamp(info):
    changed = info.st_ctime_ns if os.name == "posix" else None
    return info.st_size, info.st_mtime_ns, changed


def hash_input(path):
    if not stat.S_ISREG(path.stat().st_mode):
        raise ValueError(f"{path}: header package input must be a regular file")
    digest = hashlib.sha256()
    size = 0
    with path.open("rb") as source:
        before = os.fstat(source.fileno())
        if not stat.S_ISREG(before.st_mode):
            raise ValueError(f"{path}: header package input must be a regular file")
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
            size += len(block)
        after = os.fstat(source.fileno())
    if size != before.st_size or input_stamp(before) != input_stamp(after):
        raise ValueError(f"{path}: header package input changed while hashing")
    return size, digest.hexdigest()


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    output = io.StringIO()
    try:
        with contextlib.redirect_stdout(output):
            return report(argv)
    finally:
        write_output(output.getvalue())


def write_output(text):
    if sys.stdout is None:
        return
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


def load_manifest(path):
    try:
        with path.open(encoding="utf-8") as source:
            manifest = json.load(source)
    except json.JSONDecodeError as error:
        raise ValueError(f"{path}: invalid JSON: {error}") from error
    if not isinstance(manifest, dict) or not isinstance(manifest.get("entries"), list):
        raise ValueError(f"{path}: expected a manifest object with an entries array")
    headers = manifest.get("headers")
    if isinstance(headers, bool) or not isinstance(headers, int) or headers < 0:
        raise ValueError(f"{path}: headers must be a nonnegative integer")
    entries = {}
    folded = {}
    for index, entry in enumerate(manifest["entries"], 1):
        if not isinstance(entry, dict):
            raise ValueError(f"{path}: entry {index} must be an object")
        destination = entry.get("path")
        size = entry.get("size")
        digest = entry.get("sha256")
        if not isinstance(destination, str) or not destination or "\\" in destination:
            raise ValueError(f"{path}: entry {index} has an invalid destination")
        parts = PurePosixPath(destination).parts
        if destination != "LICENSE" and (
            PurePosixPath(destination).is_absolute()
            or destination != PurePosixPath(destination).as_posix()
            or any(part in (".", "..") for part in parts)
            or not destination.startswith("include/anyps5/")
        ):
            raise ValueError(f"{path}: invalid header destination {destination!r}")
        if isinstance(size, bool) or not isinstance(size, int) or size < 0:
            raise ValueError(f"{path}: invalid size for {destination!r}")
        if not isinstance(digest, str) or len(digest) != 64 or any(character not in "0123456789abcdef" for character in digest):
            raise ValueError(f"{path}: invalid SHA-256 for {destination!r}")
        key = destination.casefold()
        if key in folded:
            raise ValueError(f"{path}: duplicate destinations {folded[key]!r} and {destination!r}")
        folded[key] = destination
        entries[destination] = (size, digest)
    if headers != sum(destination != "LICENSE" for destination in entries):
        raise ValueError(f"{path}: headers count does not match entries")
    return entries


def compare_manifests(before, after):
    old_headers = {path: value for path, value in before.items() if path != "LICENSE"}
    new_headers = {path: value for path, value in after.items() if path != "LICENSE"}
    added = sorted(new_headers.keys() - old_headers.keys())
    removed = sorted(old_headers.keys() - new_headers.keys())
    changed = sorted(path for path in old_headers.keys() & new_headers.keys() if old_headers[path] != new_headers[path])
    old_license = before.get("LICENSE")
    new_license = after.get("LICENSE")
    license_status = (
        "unchanged" if old_license == new_license else
        "added" if old_license is None else
        "removed" if new_license is None else "changed"
    )
    result = {
        "headers": {"added": added, "removed": removed, "changed": changed,
                    "unchanged": len(old_headers.keys() & new_headers.keys()) - len(changed)},
        "license": {"status": license_status},
    }
    if old_license is not None:
        result["license"]["before_sha256"] = old_license[1]
    if new_license is not None:
        result["license"]["after_sha256"] = new_license[1]
    return result


def report(argv):
    parser = argparse.ArgumentParser(description="Inventory the public header package inputs and content hashes without creating archives")
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parent.parent)
    parser.add_argument("--compare", nargs=2, type=Path, metavar=("BEFORE", "AFTER"), help="compare two saved manifests without reading a source checkout")
    args = parser.parse_args(argv)
    try:
        if args.compare:
            before, after = (load_manifest(path) for path in args.compare)
            print(json.dumps(compare_manifests(before, after), ensure_ascii=False, indent=2))
            return 0
        root = args.root.resolve()
        libs = resolved_path(root / "core/libs")
        headers = public_headers(root)
        license_file = root / "LICENSE"
        if not license_file.is_file() or license_file.stat().st_size == 0:
            raise ValueError(f"Missing project license: {license_file}")
        inputs = [(path, "include/anyps5/" + path.relative_to(libs).as_posix()) for path in headers]
        inputs.append((license_file, "LICENSE"))
        entries = []
        for path, destination in sorted(inputs, key=lambda entry: entry[1]):
            size, digest = hash_input(path)
            if destination == "LICENSE" and size == 0:
                raise ValueError(f"Missing project license: {license_file}")
            entries.append({"path": destination, "size": size, "sha256": digest})
    except (OSError, ValueError, RuntimeError) as error:
        parser.error(str(error))
    print(json.dumps({"headers": len(headers), "entries": entries}, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
