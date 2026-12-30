import argparse
import json
import re
import sys
from pathlib import Path


SETTINGS = ("body", "wave_size", "floating_point_modes", "lds_bytes", "memory",
            "extra_bytes", "extra_sha256", "output_registers")
MODES = dict(ieee=2, denorm32=4, denorm16=4, dx10_clamp=2, round32=4, round16=4, fp16_overflow=2)
GFX12_REMOVED_MODES = ("ieee", "dx10_clamp")


def integer(value, minimum, maximum):
    return type(value) is int and minimum <= value <= maximum


def is_gfx12(target):
    return target.startswith("gfx12")


def unique_object(pairs):
    result = {}
    for name, value in pairs:
        if name in result:
            raise ValueError(f"duplicate JSON field {name!r}")
        result[name] = value
    return result


def read_report(path):
    try:
        report = json.loads(path.read_text(encoding="utf-8-sig"), object_pairs_hook=unique_object)
    except RecursionError as error:
        raise ValueError(f"{path}: JSON nested too deeply") from error
    except ValueError as error:
        raise ValueError(f"{path}: {error}") from error
    if not isinstance(report, dict):
        raise ValueError(f"{path}: expected a JSON object")
    required = {"schema_version", "assembly_target", "rows", *SETTINGS}
    missing = required - report.keys()
    if missing:
        raise ValueError(f"{path}: missing fields: {', '.join(sorted(missing))}")
    if not integer(report["schema_version"], 1, 1):
        raise ValueError(f"{path}: unsupported schema_version")
    if not isinstance(report["assembly_target"], str) or not report["assembly_target"].strip():
        raise ValueError(f"{path}: assembly_target must be nonempty text")
    modes = report["floating_point_modes"]
    if not isinstance(modes, dict) or modes.keys() != MODES.keys() or any(
            not integer(modes[name], 0, limit - 1) and not (name in GFX12_REMOVED_MODES and modes[name] is None)
            for name, limit in MODES.items()):
        raise ValueError(f"{path}: invalid floating_point_modes")
    target = report["assembly_target"]
    for name in GFX12_REMOVED_MODES:
        if is_gfx12(target) and modes[name] is not None:
            raise ValueError(f"{path}: {name} must be null on {target}, whose kernel descriptor has no {name} field")
        if not is_gfx12(target) and modes[name] is None:
            raise ValueError(f"{path}: {name} must be an integer from 0 to 1 on {target}")
    if not isinstance(report["body"], str):
        raise ValueError(f"{path}: body must be text")
    if type(report["wave_size"]) is not int or report["wave_size"] not in (32, 64):
        raise ValueError(f"{path}: wave_size must be 32 or 64")
    if not integer(report["lds_bytes"], 0, 65536):
        raise ValueError(f"{path}: invalid lds_bytes")
    if report["memory"] not in ("fine", "coarse"):
        raise ValueError(f"{path}: memory must be fine or coarse")
    if type(report["extra_bytes"]) is not int or report["extra_bytes"] < 0:
        raise ValueError(f"{path}: invalid extra_bytes")
    digest = report["extra_sha256"]
    if not isinstance(digest, str) or re.fullmatch(r"[0-9a-f]{64}", digest) is None:
        raise ValueError(f"{path}: invalid extra_sha256")
    registers = report["output_registers"]
    if not isinstance(registers, list) or not 1 <= len(registers) <= 16 or registers != [
            f"v{10 + index}" for index in range(len(registers))]:
        raise ValueError(f"{path}: output_registers must be consecutive registers starting at v10, up to v25")
    rows = report["rows"]
    if not isinstance(rows, list) or not rows:
        raise ValueError(f"{path}: rows must be a nonempty array")
    for index, row in enumerate(rows, 1):
        for name, count in (("input", 4), ("output", len(registers))):
            values = row.get(name) if isinstance(row, dict) else None
            if not isinstance(values, list) or len(values) != count or any(
                    not integer(value, 0, 0xffffffff) for value in values):
                raise ValueError(f"{path}: row {index} {name} needs {count} unsigned 32-bit integers")
    return report


def settings_difference(name, before, after):
    if name != "floating_point_modes":
        return f"incompatible reports: {name} differs"
    changed = [f"{key} {json.dumps(before[name][key])} -> {json.dumps(after[name][key])}"
               for key in sorted(before[name]) if before[name][key] != after[name][key]]
    return f"incompatible reports: floating_point_modes differs: {', '.join(changed)}"


def compare_limited(before, after, max_differences):
    for name in SETTINGS:
        if before[name] != after[name]:
            raise ValueError(settings_difference(name, before, after))
    if len(before["rows"]) != len(after["rows"]):
        raise ValueError("incompatible reports: row count differs")
    for index, (left, right) in enumerate(zip(before["rows"], after["rows"]), 1):
        if left["input"] != right["input"]:
            raise ValueError(f"incompatible reports: row {index} input differs")
    differences = []
    difference_count = 0
    for index, (left, right) in enumerate(zip(before["rows"], after["rows"]), 1):
        for register, old, new in zip(before["output_registers"], left["output"], right["output"]):
            if old != new:
                difference_count += 1
                if max_differences is None or len(differences) < max_differences:
                    differences.append((index, register, old, new))
    return difference_count, differences


def compare(before, after):
    return compare_limited(before, after, None)[1]


def nonnegative_integer(value):
    number = int(value)
    if number < 0:
        raise argparse.ArgumentTypeError("must be a nonnegative integer")
    return number


def main():
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(
        description="Compare two hw_oracle.py --json reports bit for bit without a GPU. "
                    "Inputs and settings must match; assembly targets may differ.",
        epilog="Exit codes: 0 = identical outputs, 1 = different outputs, 2 = invalid or incompatible reports. "
               "Assembly targets do not identify the physical GPU or driver.")
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    parser.add_argument("--max-differences", type=nonnegative_integer, metavar="N",
                        help="print at most N differing words (0 prints only counts); all words are still compared")
    args = parser.parse_args()
    try:
        before, after = read_report(args.before), read_report(args.after)
        if args.max_differences is None:
            differences = compare(before, after)
            difference_count = len(differences)
        else:
            difference_count, differences = compare_limited(before, after, args.max_differences)
    except (OSError, UnicodeError, ValueError) as error:
        parser.error(str(error))
    print(f"Assembly targets: {before['assembly_target']} -> {after['assembly_target']}")
    print(f"Compared {len(before['rows'])} rows x {len(before['output_registers'])} registers: "
          f"{difference_count} differing words")
    for row, register, old, new in differences:
        print(f"row {row}, {register}: 0x{old:08x} -> 0x{new:08x}")
    if len(differences) < difference_count:
        print(f"{difference_count - len(differences)} additional differing words omitted")
    return int(bool(difference_count))


if __name__ == "__main__":
    raise SystemExit(main())
