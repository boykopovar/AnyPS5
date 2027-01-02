import argparse
import errno
import hashlib
import io
import json
import math
import os
import re
import shlex
import subprocess
import sys
import threading
import tomllib
from collections import Counter
from datetime import date
from pathlib import Path, PurePosixPath, PureWindowsPath
from urllib.parse import urlsplit


SHA256 = re.compile(r"[0-9a-fA-F]{64}\Z")
VERIFY_SUMMARY = re.compile(r"^Verified (\d+) patches: (\d+) ok, (\d+) not-checked, (\d+) mismatch$", re.MULTILINE)
PATCH_ID = re.compile(r"[a-z0-9][a-z0-9_-]*\Z")
TEST_DATE = re.compile(r"\d{4}-\d{2}-\d{2}\Z")
ENTRY_FIELDS = {"titleId", "contentVersion", "patch", "targets", "id", "name", "category", "description", "tested", "notes", "contributors", "source", "revision"}
CATEGORIES = {"compatibility", "fps", "graphics", "memory", "other"}
TEST_STAGES = {"verification", "conversion", "launch", "gameplay"}
TEST_RESULTS = {"passed", "failed", "partial"}
TIMEOUT_OUTPUT_LIMIT = 4096


def relative_path(name):
    if not isinstance(name, str) or not name or "\\" in name or "\x00" in name:
        raise ValueError(f"invalid relative path: {name!r}")
    path = PurePosixPath(name)
    if path.is_absolute() or PureWindowsPath(name).drive or any(part in (".", "..") for part in name.split("/")):
        raise ValueError(f"invalid relative path: {name!r}")
    return Path(*path.parts)


def confined(root, name):
    path = relative_path(name)
    try:
        resolved = (root / path).resolve()
    except RuntimeError as error:
        raise ValueError(f"invalid relative path: {name!r}: {error}") from error
    if not resolved.is_relative_to(root.resolve()) or not resolved.is_file():
        raise ValueError(f"file missing or outside directory: {name}")
    return resolved


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def file_signature(path):
    stat = path.stat()
    return stat.st_dev, stat.st_ino, stat.st_size, stat.st_mtime_ns, stat.st_ctime_ns


def cached_sha256(path, cache):
    signature = file_signature(path)
    previous = cache.get(path)
    if previous is not None and previous[0] == signature:
        return previous[1]
    digest = sha256(path)
    if file_signature(path) != signature:
        raise ValueError(f"{path}: file changed during hashing")
    cache[path] = (signature, digest)
    return digest


def command_line(arguments):
    return subprocess.list2cmdline(arguments) if os.name == "nt" else shlex.join(arguments)


def timeout_output_tail(value):
    if isinstance(value, bytes):
        text = value.decode("utf-8", errors="replace")
    elif isinstance(value, str):
        text = value
    else:
        text = ""
    truncated = len(text) > TIMEOUT_OUTPUT_LIMIT
    if truncated:
        marker = "[earlier output truncated]\n"
        text = marker + text[-(TIMEOUT_OUTPUT_LIMIT - len(marker)):]
    return text, truncated


def conversion_arguments(args, patch):
    options = ["--patches", str(patch)]
    if args.skip_sce_module:
        options.append("--skip-sce-module")
    if args.sce_module_path:
        options.extend(("--sce-module-path", str(args.sce_module_path)))
    for module_dir in args.module_dir:
        options.extend(("--module-dir", module_dir))
    for executable in args.executable:
        options.extend(("--executable", executable))
    return options


def conversion_options(args, patch):
    return command_line(conversion_arguments(args, patch))


def unique_json_keys(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate JSON key {key!r}")
        result[key] = value
    return result



def finite_json_number(value):
    number = float(value)
    if not math.isfinite(number):
        raise ValueError(f"non-finite JSON number: {value}")
    return number


def read_catalog(directory, object_pairs_hook=None, *, strict_numbers=False):
    options = {"parse_constant": finite_json_number, "parse_float": finite_json_number} if strict_numbers else {}
    data = json.loads(confined(directory, "index.json").read_text(encoding="utf-8-sig"), object_pairs_hook=object_pairs_hook, **options)
    if not isinstance(data, dict) or set(data) != {"format", "entries"} or type(data["format"]) is not int or data["format"] != 1 or not isinstance(data["entries"], list):
        raise ValueError("catalog must have format 1 and an entries array")
    return data["entries"]


def load_catalog(directory, title, version):
    entries, _ = load_catalog_with_versions(directory, title, version)
    return entries


def load_catalog_with_versions(directory, title, version):
    entries = []
    versions = set()
    try:
        found = read_catalog(directory, object_pairs_hook=unique_json_keys, strict_numbers=True)
    except (ValueError, RecursionError) as error:
        raise ValueError(f"{Path(directory) / 'index.json'}: {error}") from error
    for number, entry in enumerate(found, 1):
        if not isinstance(entry, dict) or entry.get("titleId") != title:
            continue
        content_version = entry.get("contentVersion")
        if isinstance(content_version, str) and content_version:
            versions.add(content_version)
        if content_version == version:
            entries.append((number, entry))
    return entries, sorted(versions)


def single_line(value, field):
    if not isinstance(value, str) or not value.strip() or not value.isprintable():
        raise ValueError(f"{field} must be nonempty single-line text")
    return value


def validate_metadata(entry):
    metadata = {key: entry[key] for key in ENTRY_FIELDS - {"titleId", "contentVersion", "patch", "targets"} if key in entry}
    if "id" in metadata and (not isinstance(metadata["id"], str) or not PATCH_ID.fullmatch(metadata["id"])):
        raise ValueError("id must match [a-z0-9][a-z0-9_-]*")
    for field in ("name", "description", "notes"):
        if field in metadata:
            single_line(metadata[field], field)
    if "category" in metadata and (not isinstance(metadata["category"], str) or metadata["category"] not in CATEGORIES):
        raise ValueError("invalid category")
    if "source" in metadata:
        source = single_line(metadata["source"], "source")
        url = urlsplit(source)
        try:
            url.port
        except ValueError as error:
            raise ValueError("source must be an HTTPS URL") from error
        if url.scheme != "https" or not url.hostname or any(character.isspace() for character in source):
            raise ValueError("source must be an HTTPS URL")
    if "revision" in metadata and (type(metadata["revision"]) is not int or metadata["revision"] <= 0):
        raise ValueError("revision must be a positive integer")
    if "contributors" in metadata:
        contributors = metadata["contributors"]
        if not isinstance(contributors, list) or not contributors:
            raise ValueError("contributors must be a nonempty array")
        for contributor in contributors:
            single_line(contributor, "contributor")
        if len({contributor.strip().casefold() for contributor in contributors}) != len(contributors):
            raise ValueError("duplicate contributor")
    if "tested" in metadata:
        records = metadata["tested"]
        if not isinstance(records, list) or not records:
            raise ValueError("tested must be a nonempty array")
        for index, record in enumerate(records):
            prefix = f"tested[{index}]"
            if not isinstance(record, dict):
                raise ValueError(f"{prefix}: invalid tested record fields (expected an object)")
            missing = {"stage", "result", "evidence"} - set(record)
            extra = set(record) - {"stage", "result", "evidence", "environment", "date"}
            if missing:
                field = sorted(missing)[0]
                raise ValueError(f"{prefix}.{field}: invalid tested record fields (required field missing)")
            if extra:
                field = sorted(extra)[0]
                raise ValueError(f"{prefix}.{field}: invalid tested record fields (unknown field)")
            if not isinstance(record["stage"], str) or record["stage"] not in TEST_STAGES:
                raise ValueError(f"{prefix}.stage: invalid tested stage or result")
            if not isinstance(record["result"], str) or record["result"] not in TEST_RESULTS:
                raise ValueError(f"{prefix}.result: invalid tested stage or result")
            try:
                single_line(record["evidence"], "tested evidence")
            except ValueError as error:
                raise ValueError(f"{prefix}.evidence: {error}") from error
            if "environment" in record:
                try:
                    single_line(record["environment"], "tested environment")
                except ValueError as error:
                    raise ValueError(f"{prefix}.environment: {error}") from error
            if "date" in record:
                value = record["date"]
                if not isinstance(value, str) or not TEST_DATE.fullmatch(value):
                    raise ValueError(f"{prefix}.date: tested date must be YYYY-MM-DD")
                try:
                    date.fromisoformat(value)
                except ValueError as error:
                    raise ValueError(f"{prefix}.date: tested date must be a valid calendar date") from error
    return metadata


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


def print_metadata(metadata):
    for field, label in (("id", "ID"), ("name", "Name"), ("category", "Category"),
                         ("description", "Description"), ("revision", "Revision"),
                         ("notes", "Notes"), ("source", "Source")):
        if field in metadata:
            write_stdout(f"  {label}: {metadata[field]}\n")
    for contributor in metadata.get("contributors", []):
        write_stdout(f"  Contributor: {contributor}\n")
    for record in metadata.get("tested", []):
        detail = f"{record['stage']} {record['result']}"
        if "environment" in record:
            detail += f" on {record['environment']}"
        if "date" in record:
            detail += f" ({record['date']})"
        write_stdout(f"  Tested: {detail}: {record['evidence']}\n")


def validate_entry(directory, entry):
    required = {"titleId", "contentVersion", "patch", "targets"}
    missing = sorted(required - set(entry))
    unknown = sorted(set(entry) - ENTRY_FIELDS)
    if missing or unknown:
        details = []
        if missing:
            details.append("missing: " + ", ".join(missing))
        if unknown:
            details.append("unknown: " + ", ".join(unknown))
        raise ValueError("invalid fields (" + "; ".join(details) + ")")
    metadata = validate_metadata(entry)
    patch = confined(directory, entry["patch"])
    targets = entry["targets"]
    if not isinstance(targets, dict) or not targets:
        raise ValueError("targets must be a nonempty object")
    if any(not isinstance(name, str) or not isinstance(digest, str) or not SHA256.fullmatch(digest) for name, digest in targets.items()):
        raise ValueError("invalid target digest")
    parsed = tomllib.loads(patch.read_text(encoding="utf-8-sig"))
    patches = parsed.get("patch")
    if not isinstance(patches, list) or not patches or any(not isinstance(item, dict) or not isinstance(item.get("target"), str) for item in patches):
        raise ValueError("patch file has no valid targets")
    if set(targets) != {item["target"] for item in patches}:
        raise ValueError("target hashes must cover exactly the patch targets")
    if type(parsed.get("format")) is not int or parsed["format"] != 1:
        raise ValueError("patch file must have format 1")
    return patch, {name: digest.lower() for name, digest in targets.items()}, metadata


def filter_duplicate_verified_ids(matches, records_by_number, emit):
    id_counts = Counter(catalog_metadata["id"] for _, _, _, _, catalog_metadata in matches
                        if "id" in catalog_metadata)
    if not any(count > 1 for count in id_counts.values()):
        return matches
    unique = []
    for match in matches:
        number, entry, patch, targets, catalog_metadata = match
        identifier = catalog_metadata.get("id")
        if identifier is not None and id_counts[identifier] > 1:
            record = records_by_number[number]
            record.pop("conversion_options", None)
            record.update(status="rejected", reason=f"duplicate verified id {identifier!r}")
            emit(f"Catalog entry {number} ({entry['patch']!r}): rejected: duplicate verified id {identifier!r}")
        else:
            unique.append(match)
    return unique


def resolve_path(path):
    path = Path(path)
    try:
        resolved = path.resolve()
    except RuntimeError as error:
        raise ValueError(str(error)) from error
    except OSError as error:
        raise path_error(path, error) from error
    if resolved.is_symlink():
        try:
            resolved.stat()
        except OSError as error:
            raise path_error(path, error) from error
        raise ValueError(f"Symlink loop from {path!r}")
    return resolved


def path_error(path, error):
    if error.errno == getattr(errno, "ELOOP", None) or getattr(error, "winerror", None) == 1921:
        return ValueError(f"Symlink loop from {path!r}: {error}")
    return ValueError(str(error))


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="Recommend a local patch only after metadata, hashes and relinker verification match")
    parser.add_argument("--catalog", required=True, type=Path, help="directory containing index.json and patch files")
    parser.add_argument("--param-json", required=True, type=Path, help="title metadata file")
    parser.add_argument("--input", required=True, type=Path, help="unwrapped main ELF")
    parser.add_argument("--relinker", required=True, type=Path, help="relinker executable to run")
    parser.add_argument("--sce-module-path", type=Path, help="parent directory of bundled modules")
    parser.add_argument("--module-dir", action="append", default=[], help="module directory relative to the module parent; repeatable")
    parser.add_argument("--executable", action="append", default=[], help="additional title executable relative to the module parent; repeatable")
    parser.add_argument("--skip-sce-module", action="store_true", help="skip bundled modules during verification")
    parser.add_argument("--timeout-seconds", type=int, default=120, help="maximum seconds per relinker verification (default: 120)")
    parser.add_argument("--list-verified", action="store_true", help="list every verified catalog entry without choosing one")
    parser.add_argument("--json", action="store_true", help="emit catalog decisions as JSON")
    args = parser.parse_args(argv)
    report = {"schemaVersion": 1, "status": "error", "entries": []}

    def emit(*values, **options):
        if args.json:
            return
        if options.get("file") is sys.stderr:
            print(*values, **options)
            return
        write_stdout(options.get("sep", " ").join(str(value) for value in values) + options.get("end", "\n"))

    def finish(code, status, error=None):
        report["status"] = status
        if error is not None:
            report["error"] = str(error)
        if args.json:
            write_stdout(json.dumps(report, sort_keys=True, allow_nan=False) + "\n")
        return code
    prefix = "No verified catalog entries" if args.list_verified else "No recommendation"
    try:
        try:
            metadata = json.loads(args.param_json.read_text(encoding="utf-8-sig"), object_pairs_hook=unique_json_keys, parse_constant=finite_json_number, parse_float=finite_json_number)
        except (ValueError, RecursionError) as error:
            raise ValueError(f"{args.param_json}: {error}") from error
        if not isinstance(metadata, dict):
            raise ValueError("param.json must be an object")
        title = metadata.get("titleId")
        version = metadata.get("contentVersion")
        if not isinstance(title, str) or not title or not isinstance(version, str) or not version:
            raise ValueError("param.json needs nonempty titleId and contentVersion")
        invalid = [str(path) for path in (args.input, args.relinker) if not path.is_file()]
        if invalid:
            raise ValueError("input and relinker must be files: " + ", ".join(invalid))
        if args.skip_sce_module and args.sce_module_path:
            raise ValueError("--skip-sce-module conflicts with --sce-module-path")
        if args.skip_sce_module and args.module_dir:
            raise ValueError("--skip-sce-module conflicts with --module-dir")
        if args.skip_sce_module and args.executable:
            raise ValueError("--skip-sce-module conflicts with --executable")
        if args.timeout_seconds <= 0:
            raise ValueError("timeout-seconds must be positive")
        if args.timeout_seconds > threading.TIMEOUT_MAX:
            raise ValueError(f"timeout-seconds must be at most {threading.TIMEOUT_MAX:.0f}")
        root = resolve_path(args.sce_module_path or args.input.parent)
        if not root.is_dir():
            raise ValueError(f"module parent must be a directory: {root}")
        for executable in args.executable:
            confined(root, executable)
        catalog = resolve_path(args.catalog)
        matches = []
        hash_cache = {}
        entries, available_versions = load_catalog_with_versions(catalog, title, version)
        if not entries:
            emit(f"{prefix}: no catalog entry for {title} {version}.")
            if not args.json and available_versions:
                shown = available_versions[:10]
                suffix = f" (+{len(available_versions) - len(shown)} more)" if len(available_versions) > len(shown) else ""
                emit(f"Available content versions for {title} (unverified): {', '.join(shown)}{suffix}")
            return finish(1, "no_match")
        relinker_errors = False
        records_by_number = {}
        for number, entry in entries:
            record = {"number": number, "patch": entry.get("patch"), "status": "rejected"}
            report["entries"].append(record)
            records_by_number[number] = record
            label = f"Catalog entry {number} ({entry.get('patch')!r})"
            try:
                patch, targets, catalog_metadata = validate_entry(catalog, entry)
            except (OSError, ValueError, RecursionError, tomllib.TOMLDecodeError) as error:
                record["reason"] = str(error)
                emit(f"{label}: rejected: {error}")
                continue
            errors = []
            for name, expected in targets.items():
                try:
                    source = resolve_path(args.input) if name == args.input.name else confined(root, name)
                    actual = cached_sha256(source, hash_cache)
                    if actual != expected:
                        errors.append(f"{name}: SHA-256 mismatch ({actual})")
                except (OSError, ValueError) as error:
                    errors.append(f"{name}: {error}")
            if errors:
                record["reason"] = "; ".join(errors)
                emit(f"{label}: rejected: {'; '.join(errors)}")
                continue
            command = [str(resolve_path(args.relinker)), "--verify-patches", str(patch)]
            if args.skip_sce_module:
                command.append("--skip-sce-module")
            if args.sce_module_path:
                command.extend(("--sce-module-path", str(args.sce_module_path)))
            for module_dir in args.module_dir:
                command.extend(("--module-dir", module_dir))
            for executable in args.executable:
                command.extend(("--executable", executable))
            command.append(str(args.input))
            try:
                result = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace",
                                        timeout=args.timeout_seconds)
            except subprocess.TimeoutExpired as error:
                record["reason"] = "verification_timeout"
                stdout_tail, stdout_truncated = timeout_output_tail(error.stdout)
                stderr_tail, stderr_truncated = timeout_output_tail(error.stderr)
                record["verification"] = {
                    "timeout_seconds": args.timeout_seconds,
                    "stdout_tail": stdout_tail,
                    "stdout_truncated": stdout_truncated,
                    "stderr_tail": stderr_tail,
                    "stderr_truncated": stderr_truncated,
                }
                emit(f"{label}: rejected: relinker verification exceeded {args.timeout_seconds} seconds")
                continue
            summary = VERIFY_SUMMARY.search(result.stdout)
            verified = tuple(map(int, summary.groups())) if summary else None
            record["verification"] = {"exit_code": result.returncode, "summary": verified,
                                      "stdout": result.stdout, "stderr": result.stderr}
            if result.returncode:
                detail = (result.stdout + result.stderr).strip()
                if result.returncode == 1 and verified and verified[3] > 0:
                    record["reason"] = "verification_mismatch"
                    emit(f"{label}: rejected by relinker: {detail}")
                    continue
                if result.returncode == 2:
                    record["reason"] = "relinker_error"
                    emit(f"{label}: relinker error (exit 2): {detail}")
                    relinker_errors = True
                    continue
                raise ValueError(f"{label}: relinker error (exit {result.returncode}): {detail}")
            if not verified:
                raise ValueError(f"{label}: relinker produced no verification summary")
            if verified[0] == 0 or verified[1] != verified[0] or verified[2] or verified[3]:
                record["reason"] = "verification_unconfirmed"
                emit(f"{label}: rejected: relinker did not confirm every patch")
                continue
            record.update(status="verified", targets=targets, metadata=catalog_metadata,
                          conversion_options=conversion_arguments(args, patch))
            matches.append((number, entry, patch, targets, catalog_metadata))
        matches = filter_duplicate_verified_ids(matches, records_by_number, emit)
        if args.list_verified and matches:
            emit(f"Verified catalog entries: {len(matches)}")
            emit("Choose one patch file; listed entries are not combined.")
            for number, entry, patch, targets, catalog_metadata in matches:
                emit(f"Catalog entry {number}: {patch}")
                if not args.json:
                    print_metadata(catalog_metadata)
                for name, digest in targets.items():
                    emit(f"  {name} SHA-256 {digest}")
                emit(f"Use these options when converting:\n  {conversion_options(args, patch)}")
            return finish(0, "verified_list")
        if len(matches) == 1:
            number, entry, patch, targets, catalog_metadata = matches[0]
            emit(f"Recommended: {patch} (catalog entry {number})")
            if not args.json:
                print_metadata(catalog_metadata)
            for name, digest in targets.items():
                emit(f"  {name} SHA-256 {digest}")
            emit(f"Use these options when converting:\n  {conversion_options(args, patch)}")
            report["recommended_entry"] = number
            return finish(0, "recommended")
        if len(matches) > 1:
            emit("No recommendation: multiple verified catalog entries match; use --list-verified to see them.")
            return finish(1, "multiple_matches")
        if relinker_errors:
            emit(f"{prefix}: relinker errors occurred; see catalog entries above.", file=sys.stderr)
            return finish(2, "error", "relinker errors occurred")
        emit(f"{prefix}: no catalog entry passed all checks.")
        return finish(1, "rejected")
    except (OSError, ValueError, RecursionError, json.JSONDecodeError, tomllib.TOMLDecodeError) as error:
        emit(f"Patch advisor: {error}", file=sys.stderr)
        return finish(2, "error", error)


if __name__ == "__main__":
    raise SystemExit(main())
