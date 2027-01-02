import argparse
import errno
import io
import json
import os
import re
import sys
from collections import defaultdict
from dataclasses import dataclass
from pathlib import Path, PureWindowsPath


ROOT = Path(__file__).resolve().parent.parent
PRX_DIR = ROOT / "core" / "libs" / "prx"

SOURCE_EXTENSIONS = (".cpp", ".hpp", ".h", ".c")
SKIP_DIRS = {"test", "tests", "build", ".git", "3rdparty"}

DECIMAL_CODE = re.compile(r"([+-]?)([0-9]+)")
ERROR_VALUE = r"(0[xX]8[0-9A-Fa-f]{7}|-[1-9][0-9]{9}|SceKernelError\([0-9]{1,5}\)|SCE_KERNEL_ERROR_[A-Z0-9_]+)[uUlL]*"
VALUE_EXPR = rf"(?:static_cast<[^>]+>\s*\(\s*|\(\s*(?:unsigned\s+|signed\s+|std::)?(?:int|int32_t|uint32_t|long)\s*\)\s*|\(\s*)?{ERROR_VALUE}\s*\)?"

CONST_DECL = re.compile(
    rf"^\s*(?:inline\s+)?(?:static\s+)?(?:constexpr|const)\s+[A-Za-z0-9_:\s<>]+\b"
    rf"(?P<name>[A-Za-z_][A-Za-z0-9_]*)\s*=\s*{VALUE_EXPR}\s*;\s*$"
)
DEFINE_DECL = re.compile(
    rf"^\s*#\s*define\s+(?P<name>[A-Za-z_][A-Za-z0-9_]*)\s+\(?\s*{VALUE_EXPR}\s*\)?\s*$"
)
ENUM_DECL = re.compile(
    rf"^\s*(?P<name>[A-Za-z_][A-Za-z0-9_]*)\s*=\s*{VALUE_EXPR}\s*,?\s*$"
)

SIGNED_DECL = re.compile(
    r"^\s*(?:(?:inline|static|constexpr|const)\s+)+"
    r"(?:(?:std::)?int(?:32_t)?\s|auto\s[^=]*=\s*(?:static_cast<\s*(?:std::)?int(?:32_t)?\s*>|\(\s*(?:std::)?int(?:32_t)?\s*\)))"
)

ERROR_NAME_TOKEN = re.compile(
    r"(?:^|_)ERR(?:OR|NO)?(?:_|$)|(?:^|[a-z0-9])Err(?:or|no)?(?:[A-Z0-9_]|$)"
)


@dataclass(frozen=True)
class ErrorDefinition:
    code: int
    name: str
    library: str
    path: str
    line: int

    @property
    def hex_code(self):
        return f"0x{self.code:08X}"

    @property
    def signed_code(self):
        return to_signed_int32(self.code)

    @property
    def facility(self):
        return (self.code >> 16) & 0x0FFF

    @property
    def subcode(self):
        return self.code & 0xFFFF

    def to_dict(self):
        return {
            "code": self.hex_code,
            "signed": self.signed_code,
            "facility": f"0x{self.facility:03X}",
            "subcode": f"0x{self.subcode:04X}",
            "name": self.name,
            "library": self.library,
            "path": self.path,
            "line": self.line,
        }


def to_signed_int32(value):
    unsigned = value & 0xFFFFFFFF
    return unsigned - 0x100000000 if unsigned & 0x80000000 else unsigned


def is_error_identifier(name):
    if name.startswith(("SCE_", "INVALID_", "NOT_")):
        return True
    return ERROR_NAME_TOKEN.search(name) is not None


def parse_error_code(text):
    raw = text.strip()
    if not raw:
        return None
    if re.fullmatch(r"0[xX][0-9A-Fa-f]{1,8}", raw):
        return int(raw, 16)
    if re.fullmatch(r"[0-9A-Fa-f]{8}", raw) and any(ch in "abcdefABCDEF" for ch in raw):
        return int(raw, 16)
    if re.fullmatch(r"8[0-9A-Fa-f]{7}", raw):
        return int(raw, 16)
    decimal = DECIMAL_CODE.fullmatch(raw)
    if decimal:
        sign, digits = decimal.groups()
        significant = digits.lstrip("0") or "0"
        if len(significant) > 10:
            return None
        value = int(sign + significant, 10)
        if -(1 << 31) <= value < (1 << 32):
            return value & 0xFFFFFFFF
    return None


def parse_facility(text):
    raw = text.strip()
    if re.fullmatch(r"(?:0[xX])?[0-9A-Fa-f]{1,8}", raw):
        value = int(raw, 16)
        if 0x8000 <= value <= 0x8FFF:
            return value & 0x0FFF
        if value <= 0x0FFF:
            return value
    else:
        value = parse_error_code(raw)
        if value is None:
            raise ValueError(f"invalid facility value: {text!r}")
    if 0x80000000 <= value <= 0x8FFFFFFF:
        return (value >> 16) & 0x0FFF
    raise ValueError(f"facility out of range (expected 0x000..0xFFF, 0x8XXX or a full 0x8XXXXXXX code): {text!r}")


def decode_code(code):
    unsigned = code & 0xFFFFFFFF
    return {
        "code": f"0x{unsigned:08X}",
        "unsigned": unsigned,
        "signed": to_signed_int32(unsigned),
        "is_error": bool(unsigned & 0x80000000),
        "category": (unsigned >> 28) & 0x7,
        "facility": f"0x{(unsigned >> 16) & 0x0FFF:03X}",
        "facility_prefix": f"0x{(unsigned >> 16) & 0xFFFF:04X}",
        "subcode": f"0x{unsigned & 0xFFFF:04X}",
    }


def library_for_path(path, prx_root):
    flavor = PureWindowsPath if os.name == "nt" else Path
    try:
        relative = flavor(str(path)).relative_to(flavor(str(prx_root)))
    except ValueError:
        return path.parent.name
    return relative.parts[0] if relative.parts else prx_root.name


def scan_file(path, prx_root, repo_root):
    try:
        text = path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return []
    library = library_for_path(path, prx_root)
    try:
        rel_path = path.relative_to(repo_root).as_posix()
    except ValueError:
        rel_path = path.as_posix()
    results = []
    kernel = {}
    for line_no, line in enumerate(text.splitlines(), 1):
        line = line.partition("//")[0]
        if not any(token in line for token in ("0x8", "0X8", "-", "SCE_KERNEL_ERROR_")):
            continue
        match = CONST_DECL.match(line) or DEFINE_DECL.match(line) or ENUM_DECL.match(line)
        if match is None:
            continue
        name = match.group("name")
        value = match.group(2)
        if value.startswith("SceKernelError("):
            number = int(value.removeprefix("SceKernelError(").removesuffix(")"))
            if number > 0xffff:
                continue
            code = 0x80020000 | number
        elif value.startswith("SCE_KERNEL_ERROR_"):
            if value not in kernel:
                continue
            code = kernel[value]
        else:
            code = parse_error_code(value)
        if code is None or not 0x80000000 < code <= 0x8fffffff:
            continue
        if name.startswith("SCE_KERNEL_ERROR_"):
            kernel[name] = code
        if not is_error_identifier(name) and SIGNED_DECL.match(line) is None:
            continue
        results.append(ErrorDefinition(code, name, library, rel_path, line_no))
    return results


def scan_definitions(prx_root, repo_root=None):
    root = Path(prx_root)
    base = Path(repo_root) if repo_root is not None else root
    definitions = []
    if not root.exists():
        return definitions
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = sorted(d for d in dirnames if d.lower() not in SKIP_DIRS)
        for filename in sorted(filenames):
            if not filename.endswith(SOURCE_EXTENSIONS):
                continue
            definitions.extend(scan_file(Path(dirpath) / filename, root, base))
    return definitions


def build_facilities(definitions):
    grouped = defaultdict(lambda: {"libraries": set(), "codes": set(), "definitions": 0})
    for item in definitions:
        entry = grouped[item.facility]
        entry["libraries"].add(item.library)
        entry["codes"].add(item.code)
        entry["definitions"] += 1
    rows = []
    for facility in sorted(grouped):
        entry = grouped[facility]
        rows.append({
            "facility": f"0x{facility:03X}",
            "prefix": f"0x{0x8000 | facility:04X}",
            "unique_codes": len(entry["codes"]),
            "definitions": entry["definitions"],
            "libraries": sorted(entry["libraries"]),
        })
    return rows


def find_conflicts(definitions):
    by_name = defaultdict(list)
    by_code_in_lib = defaultdict(list)
    for item in definitions:
        key = (None, item.name) if item.name.startswith("SCE_") else (item.library, item.name)
        by_name[key].append(item)
        by_code_in_lib[(item.library, item.code)].append(item)

    name_conflicts = []
    for (library, name) in sorted(by_name, key=lambda pair: (pair[0] or "", pair[1])):
        entries = by_name[(library, name)]
        codes = sorted({entry.code for entry in entries})
        if len(codes) > 1:
            conflict = {
                "name": name,
                "codes": [f"0x{code:08X}" for code in codes],
                "definitions": [entry.to_dict() for entry in entries],
            }
            if library is not None:
                conflict["library"] = library
            name_conflicts.append(conflict)

    code_conflicts = []
    for (library, code) in sorted(by_code_in_lib):
        entries = by_code_in_lib[(library, code)]
        names = sorted({entry.name for entry in entries})
        if len(names) > 1:
            code_conflicts.append({
                "library": library,
                "code": f"0x{code:08X}",
                "names": names,
                "definitions": [entry.to_dict() for entry in entries],
            })

    return {"name_conflicts": name_conflicts, "code_conflicts": code_conflicts}


def load_conflict_baseline(path):
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError) as error:
        raise ValueError(f"cannot read conflict baseline {path}: {error}") from error
    if not isinstance(value, dict) or not isinstance(value.get("name_conflicts"), list):
        raise ValueError(f"conflict baseline {path}: expected a JSON conflict report with name_conflicts")
    baseline = {}
    for index, conflict in enumerate(value["name_conflicts"]):
        location = f"{path}.name_conflicts[{index}]"
        if not isinstance(conflict, dict) or not isinstance(conflict.get("name"), str):
            raise ValueError(f"{location}: expected a conflict object with a name")
        library = conflict.get("library")
        codes = conflict.get("codes")
        if library is not None and not isinstance(library, str):
            raise ValueError(f"{location}.library: expected a string or null")
        if not isinstance(codes, list) or not all(isinstance(code, str) for code in codes):
            raise ValueError(f"{location}.codes: expected an array of code strings")
        baseline.setdefault((library, conflict["name"]), set()).update(codes)
    return baseline


def new_name_conflicts(report, baseline):
    added = []
    for conflict in report["name_conflicts"]:
        key = (conflict.get("library"), conflict["name"])
        new_codes = sorted(set(conflict["codes"]) - baseline.get(key, set()))
        if new_codes:
            added.append({**conflict, "new_codes": new_codes})
    return added


def render_new_name_conflicts(conflicts):
    if not conflicts:
        return "No new name conflicts since baseline."
    lines = [f"New name conflicts since baseline ({len(conflicts)}):"]
    for item in conflicts:
        lines.append(f"  {item['name']} -> {', '.join(item['codes'])} (new: {', '.join(item['new_codes'])})")
        for definition in item["definitions"]:
            lines.append(f"    {definition['code']}  [{definition['library']}]  "
                         f"{definition['path']}:{definition['line']}")
    return "\n".join(lines)


def filter_definitions(definitions, *, library=None, facility=None):
    result = definitions
    if library is not None:
        needle = library.lower()
        result = [item for item in result if needle in item.library.lower()]
    if facility is not None:
        result = [item for item in result if item.facility == facility]
    return result


def query_code(definitions, code):
    decoded = decode_code(code)
    exact = [item for item in definitions if item.code == (code & 0xFFFFFFFF)]
    facility = (code >> 16) & 0x0FFF
    facility_defs = [item for item in definitions if item.facility == facility]
    facility_libraries = sorted({item.library for item in facility_defs})
    return {
        "kind": "code",
        "decoded": decoded,
        "matches": [item.to_dict() for item in exact],
        "facility_libraries": facility_libraries,
        "facility_code_count": len({item.code for item in facility_defs}),
    }


def query_name(definitions, pattern, *, exact=False):
    needle = pattern.lower()
    matches = [item for item in definitions if item.name == pattern] if exact else [
        item for item in definitions if needle in item.name.lower()]
    return {
        "kind": "name",
        "query": pattern,
        "matches": [item.to_dict() for item in matches],
    }


def render_code_result(result):
    decoded = result["decoded"]
    lines = [
        f"{decoded['code']} (signed {decoded['signed']}, facility {decoded['facility']}, subcode {decoded['subcode']})"
    ]
    matches = result["matches"]
    if matches:
        for item in matches:
            lines.append(f"  {item['name']}  [{item['library']}]  {item['path']}:{item['line']}")
    else:
        if result["facility_libraries"]:
            libs = ", ".join(result["facility_libraries"])
            count = result["facility_code_count"]
            lines.append(
                f"  No exact definition found; facility {decoded['facility']} is used by "
                f"{libs} ({count} unique code{'s' if count != 1 else ''})."
            )
        else:
            lines.append("  No matching definition or known facility found.")
    return "\n".join(lines)


def render_name_result(result):
    matches = result["matches"]
    lines = [f"Name search: {result['query']} ({len(matches)} match{'es' if len(matches) != 1 else ''})"]
    if not matches:
        lines.append("  No matching error definitions found.")
        return "\n".join(lines)
    for item in matches:
        lines.append(
            f"  {item['code']} ({item['signed']})  {item['name']}  [{item['library']}]  {item['path']}:{item['line']}"
        )
    return "\n".join(lines)


def render_facilities(rows):
    if not rows:
        return "No SCE error facilities found."
    lines = [f"Found {len(rows)} SCE error {'facility' if len(rows) == 1 else 'facilities'}:"]
    summaries = []
    for row in rows:
        count = row["unique_codes"]
        summary = f"{count:3d} code{'s' if count != 1 else ''}"
        if row["definitions"] > count:
            summary += f" ({row['definitions']} definitions)"
        summaries.append(summary)
    width = max(map(len, summaries))
    for row, summary in zip(rows, summaries):
        lines.append(f"  {row['prefix']} ({row['facility']})  {summary:<{width}}  {', '.join(row['libraries'])}")
    return "\n".join(lines)


def render_conflicts(report):
    name_conflicts = report["name_conflicts"]
    code_conflicts = report["code_conflicts"]
    lines = []
    if not name_conflicts and not code_conflicts:
        return "No error code conflicts found."
    if name_conflicts:
        lines.append(f"Name conflicts ({len(name_conflicts)}):")
        for item in name_conflicts:
            lines.append(f"  {item['name']} -> {', '.join(item['codes'])}")
            for defn in item["definitions"]:
                lines.append(f"    {defn['code']}  [{defn['library']}]  {defn['path']}:{defn['line']}")
    if code_conflicts:
        lines.append(f"Same-library code aliases ({len(code_conflicts)}):")
        for item in code_conflicts:
            lines.append(f"  [{item['library']}] {item['code']} -> {', '.join(item['names'])}")
            for defn in item["definitions"]:
                lines.append(f"    {defn['name']}  {defn['path']}:{defn['line']}")
    return "\n".join(lines)


def render_listing(definitions):
    if not definitions:
        return "No matching error definitions found."
    lines = [f"Found {len(definitions)} error definition{'s' if len(definitions) != 1 else ''}:"]
    for item in definitions:
        lines.append(
            f"  {item.hex_code} ({item.signed_code})  {item.name}  [{item.library}]  {item.path}:{item.line}"
        )
    return "\n".join(lines)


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

    parser = argparse.ArgumentParser(
        description="decode and search PlayStation SCE error codes defined in core/libs/prx"
    )
    parser.add_argument(
        "queries",
        nargs="*",
        help="error code (hex like 0x80020016 or signed int like -2147352554) or name substring",
    )
    parser.add_argument("--library", help="filter by PRX library name substring")
    parser.add_argument("--facility", help="filter by hex facility or prefix (0x002, 0x8002), or a full hex or decimal code")
    parser.add_argument("--facilities", action="store_true", help="list all discovered error facilities")
    parser.add_argument("--conflicts", action="store_true", help="report conflicting names or same-library code aliases")
    parser.add_argument("--baseline", type=Path,
                        help="with --conflicts, compare name conflicts against a saved --conflicts --json report")
    parser.add_argument("--root", type=Path, default=PRX_DIR, help="PRX directory to scan (default: core/libs/prx)")
    parser.add_argument("--json", action="store_true", help="emit machine-readable JSON")
    parser.add_argument("--exact-name", action="store_true", help="match name queries exactly and case-sensitively; write hex codes with 0x")
    argv = sys.argv[1:] if argv is None else list(argv)
    end_of_options = argv.index("--") if "--" in argv else len(argv)
    args, unknown = parser.parse_known_intermixed_args(argv[:end_of_options])
    if unknown or args.facilities or args.conflicts:
        args = parser.parse_args(argv)
    else:
        args.queries.extend(argv[end_of_options + 1:])

    if args.facilities and args.conflicts:
        parser.error("--facilities cannot be combined with --conflicts")
    if args.facilities and args.queries:
        parser.error("--facilities cannot be combined with positional queries")
    if args.conflicts and args.queries:
        parser.error("--conflicts cannot be combined with positional queries")

    facility_filter = None
    if args.facility is not None:
        try:
            facility_filter = parse_facility(args.facility)
        except ValueError as error:
            parser.error(str(error))

    if not args.root.is_dir():
        parser.error(f"scan root must be an existing directory: {args.root}")
    if args.baseline is not None and not args.conflicts:
        parser.error("--baseline requires --conflicts")
    repo_root = ROOT if args.root.resolve() == PRX_DIR.resolve() else args.root
    definitions = filter_definitions(
        scan_definitions(args.root, repo_root),
        library=args.library,
        facility=facility_filter,
    )

    if args.facilities:
        rows = build_facilities(definitions)
        if args.json:
            write_stdout(json.dumps(rows, indent=2) + "\n")
        else:
            write_stdout(render_facilities(rows) + "\n")
        return 0

    if args.conflicts:
        report = find_conflicts(definitions)
        if args.baseline is not None:
            try:
                added = new_name_conflicts(report, load_conflict_baseline(args.baseline))
            except ValueError as error:
                parser.error(str(error))
            if args.json:
                write_stdout(json.dumps({**report, "new_name_conflicts": added}, indent=2) + "\n")
            else:
                write_stdout(render_conflicts(report) + "\n\n" + render_new_name_conflicts(added) + "\n")
            return 1 if added else 0
        if args.json:
            write_stdout(json.dumps(report, indent=2) + "\n")
        else:
            write_stdout(render_conflicts(report) + "\n")
        return 0

    if not args.queries:
        if args.exact_name:
            parser.error("--exact-name requires a name query")
        if args.library is None and facility_filter is None:
            parser.error("provide a query, --library, --facility, --facilities, or --conflicts")
        if args.json:
            write_stdout(json.dumps([item.to_dict() for item in definitions], indent=2) + "\n")
        else:
            write_stdout(render_listing(definitions) + "\n")
        return 0

    results = []
    for query in args.queries:
        code = None if args.exact_name and query.isidentifier() else parse_error_code(query)
        if code is None and DECIMAL_CODE.fullmatch(query.strip()):
            parser.error("decimal error code must fit in a signed or unsigned 32-bit integer")
        if code is not None:
            results.append(query_code(definitions, code))
        else:
            results.append(query_name(definitions, query, exact=args.exact_name))

    if args.json:
        write_stdout(json.dumps(results, indent=2) + "\n")
    else:
        rendered = [
            render_code_result(item) if item["kind"] == "code" else render_name_result(item)
            for item in results
        ]
        write_stdout("\n\n".join(rendered) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
