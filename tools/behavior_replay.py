"""Compare authorized reference measurements or generate a C++ AudioOut case.

Each JSON line is a call with function, args (array), result, and optional
outputs, callbacks, state, cleanup or other observations. Use stable logical
thread names. Top-level time_us and tid are ignored. Wrap non-null identities
as {"$handle":7} or {"$pointer":"0xabc"}. Null is JSON null. Use a distinct
identity for each lifetime. --per-thread ignores interleaving across threads.
Use --cases for unordered unique string case IDs in the case field.
--generate PATH accepts one AudioOut stream with Init, Open, Output and Close.
Use tagged handles for successful opens, scalar errors and a tagged pointer
or null for Output. Output data becomes silence. Only signed 16-bit stereo
(format 1) is supported. Review the scaffold before registering it in CTest.
"""

import argparse
import errno
import io
import json
import math
import os
import sys
from collections import defaultdict
from pathlib import Path

from performance_compare import unique_json_object


def calls(path):
    with path.open("rb") as source:
        records = (line for block in source for line in block.splitlines())
        for i, record in enumerate(records, 1):
            try:
                line = record.decode("utf-8-sig" if i == 1 else "utf-8")
                row = json.loads(line, object_pairs_hook=unique_json_object)
            except json.JSONDecodeError as error:
                raise ValueError(f"{path}: line {i}, column {error.colno}: {error.msg}") from error
            except ValueError as error:
                raise ValueError(f"{path}: line {i}: {error}") from error
            if (not isinstance(row, dict) or not isinstance(row.get("function"), str) or not row["function"]
                    or not isinstance(row.get("args"), list) or "result" not in row):
                raise ValueError(f"{path}: invalid call on line {i}")
            yield row


def normalize(value, ids):
    if isinstance(value, dict):
        if len(value) == 1 and next(iter(value)) in ("$handle", "$pointer"):
            kind, key = next(iter(value.items()))
            if type(key) not in (int, str):
                raise ValueError("invalid identity")
            return {kind: ids[kind].setdefault(key, len(ids[kind]))}
        return {k: normalize(value[k], ids) for k in sorted(value)}
    if isinstance(value, list):
        return [normalize(v, ids) for v in value]
    if isinstance(value, float) and not math.isfinite(value):
        raise ValueError("non-finite measurement")
    return value


def differences(left, right, tolerance, path=()):
    if type(left) is not type(right):
        yield dict(path=path, expected=left, actual=right)
    elif isinstance(left, list):
        for index, (expected, actual) in enumerate(zip(left, right)):
            yield from differences(expected, actual, tolerance, path + (index,))
        for index in range(min(len(left), len(right)), max(len(left), len(right))):
            yield dict(path=path + (index,), missing="reference" if index >= len(left) else "actual")
    elif isinstance(left, dict):
        for key in sorted(left.keys() | right.keys()):
            if key not in left or key not in right:
                yield dict(path=path + (key,), missing="reference" if key not in left else "actual")
            else:
                yield from differences(left[key], right[key], tolerance, path + (key,))
    elif isinstance(left, float):
        if abs(left - right) > tolerance:
            yield dict(path=path, expected=left, actual=right)
    elif left != right:
        yield dict(path=path, expected=left, actual=right)


def tracks(rows, mode, side="input"):
    groups = defaultdict(list)
    for i, row in enumerate(rows, 1):
        key = row.get("case") if mode == "cases" else row.get("thread") if mode == "threads" else "sequence"
        if not isinstance(key, str) or not key:
            field = "case" if mode == "cases" else "thread"
            raise ValueError(f"{side} call {i}: expected a nonempty {field} string")
        if mode == "cases" and key in groups:
            raise ValueError(f"{side} call {i}: duplicate case from call {groups[key][0][0]}")
        groups[key].append((i, {k: v for k, v in row.items() if k not in ("tid", "time_us")}))
    return groups


def first_divergence(a, b, tolerance):
    for i in range(max(len(a), len(b))):
        left, right = (seq[i] if i < len(seq) else (None, None) for seq in (a, b))
        mismatch = list(differences(left[1], right[1], tolerance))
        if mismatch:
            retry = 0
            if right[1]:
                for j in range(i + 1, len(b)):
                    row = b[j][1]
                    if row["function"] != right[1]["function"] or any(differences(row["args"], right[1]["args"], 0)):
                        break
                    retry += 1
            return dict(matched=i, reference_line=left[0], actual_line=right[0],
                        reference_function=left[1] and left[1]["function"],
                        actual_function=right[1] and right[1]["function"], changes=mismatch, retries=retry)
    return None


def compare_behavior(reference, actual, mode="sequence", tolerance=0):
    if not math.isfinite(tolerance) or tolerance < 0:
        raise ValueError("invalid absolute tolerance")
    a, b = tracks(reference, mode, "reference"), tracks(actual, mode, "actual")
    keys = sorted(a.keys() | b.keys())
    if not keys:
        raise ValueError("no measurements")
    common = a.keys() & b.keys()
    for groups in (a, b):
        identities = defaultdict(dict)
        for key in sorted(common) + sorted(groups.keys() - common):
            if mode == "cases":
                identities.clear()
            groups[key] = [(i, normalize(row, identities)) for i, row in groups[key]]
    mismatches = {}
    for key in keys:
        result = first_divergence(a[key], b[key], tolerance)
        if result:
            mismatches[key] = result
    return dict(tracks=len(keys), matching=len(keys) - len(mismatches), mismatches=mismatches)


def identity(value, kind):
    if not isinstance(value, dict) or set(value) != {kind} or type(value[kind]) not in (int, str):
        raise ValueError("expected tagged " + kind)
    return value[kind]


def scalar(value):
    if type(value) is not int or not -(1 << 31) <= value < (1 << 31):
        raise ValueError("expected signed 32-bit value")
    return str(value)


def generate_regression(rows):
    handles = {}
    lines = ['#include "prx/libSceAudioOut/include/AudioOut.hpp"', "#include <memory>", "#include <cstdint>", "",
             "int main() {"]
    count = 0
    for row in rows:
        name, args, result = row["function"], row["args"], row["result"]
        if not name.startswith("sceAudioOut"):
            continue
        count += 1
        if name == "sceAudioOutInit" and not args:
            call = name + "()"
        elif name == "sceAudioOutOpen" and len(args) == 6:
            call = name + "(" + ", ".join(map(scalar, args)) + ")"
            if isinstance(result, dict):
                key = identity(result, "$handle")
                if key in handles or args[5] != 1 or not 1 <= args[3] <= 8192:
                    raise ValueError("duplicate port or unsupported format or grain")
                port = f"port{count}"
                handles[key] = port
                lines.extend([f"    const int {port} = {call};", f"    if ({port} <= 0) return 1;",
                              f"    auto {port}Data = std::make_unique<std::int16_t[]>({2 * args[3]});"])
                continue
            if result >= 0:
                raise ValueError("tag successful open handles")
        elif (name, len(args)) in (("sceAudioOutClose", 1), ("sceAudioOutOutput", 2)):
            key = identity(args[0], "$handle")
            if key not in handles:
                raise ValueError("missing open")
            port = handles[key]
            if len(args) == 1:
                call = f"{name}({port})"
                if result == 0:
                    del handles[key]
            else:
                if args[1] is not None:
                    identity(args[1], "$pointer")
                data = "nullptr" if args[1] is None else port + "Data.get()"
                call = f"{name}({port}, {data})"
        else:
            raise ValueError("unsupported AudioOut call")
        lines.append(f"    if ({call} != {scalar(result)}) return 1;")
        if name == "sceAudioOutClose" and result == 0:
            lines.append(f"    {port}Data.reset();")
    if not count or handles:
        raise ValueError("expected a complete AudioOut sequence")
    return "\n".join(lines + ["    return 0;", "}", ""])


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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("actual", nargs="?", type=Path)
    parser.add_argument("--atol", type=float, default=0)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--per-thread", action="store_true")
    mode.add_argument("--cases", action="store_true")
    mode.add_argument("--generate", type=Path)
    args = parser.parse_args()
    if args.generate and args.atol != 0:
        parser.error("--atol is only used when comparing captures")
    try:
        if args.generate and not args.actual:
            code = generate_regression(calls(args.reference))
            with args.generate.open("x", encoding="utf-8") as out:
                out.write(code)
        elif args.actual and not args.generate:
            mode = "cases" if args.cases else "threads" if args.per_thread else "sequence"
            result = compare_behavior(calls(args.reference), calls(args.actual), mode, args.atol)
            write_stdout(json.dumps(result, indent=2) + "\n")
            if result["mismatches"]:
                raise SystemExit(1)
        else:
            parser.error("provide either an actual capture or --generate")
    except (OSError, ValueError, TypeError, KeyError, AttributeError, OverflowError, RecursionError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
