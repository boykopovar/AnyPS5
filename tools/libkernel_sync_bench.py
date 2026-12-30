import argparse
import errno
import io
import math
import os
import re
import statistics
import subprocess
import sys
from pathlib import Path


def run(executable, affinity, scale, select):
    command = [str(executable), "--bench", f"--scale={scale}"]
    if affinity:
        command.append(f"--affinity={affinity}")
    if select:
        command.append(f"--filter={select}")
    completed = subprocess.run(command, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=300)
    if completed.returncode or "guest_kernel_sync_contention: ok" not in completed.stdout:
        raise RuntimeError(f"{command}: {completed.returncode}\n{completed.stdout}\n{completed.stderr}")
    rows = {}
    for line_number, line in enumerate(completed.stdout.splitlines(), 1):
        words = line.split()
        if len(words) < 2 or "=" not in words[1]:
            continue
        if words[0] in rows:
            raise ValueError(f"{executable}: duplicate benchmark scenario {words[0]!r} on line {line_number}")
        metrics = {}
        for word in words[1:]:
            key, separator, raw = word.partition("=")
            if not separator or not key:
                raise ValueError(f"{executable}: invalid benchmark output on line {line_number}: {line}")
            if key in metrics:
                raise ValueError(f"{executable}: duplicate metric {key!r} in {words[0]!r} on line {line_number}")
            try:
                value = float(raw)
            except ValueError:
                raise ValueError(f"{executable}: invalid benchmark output on line {line_number}: {line}") from None
            if not math.isfinite(value):
                raise ValueError(f"{executable}: non-finite benchmark metric on line {line_number}: {line}")
            metrics[key] = value
        rows[words[0]] = metrics
    if not rows:
        raise ValueError(f"{executable}: no benchmark scenarios matched {select!r}")
    return rows


def spread(values):
    middle = statistics.median(values)
    return (max(values) - min(values)) / middle * 100 if middle else 0.0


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


def parse_affinity_mask(text):
    value = text.strip(" \t\n\r\v\f")
    match = re.fullmatch(r"\+?(?:0[xX][0-9a-fA-F]+|(?P<octal>0[0-7]*)|[1-9][0-9]*)", value)
    if match and 0 < int(value, 8 if match["octal"] else 0) < 1 << 64:
        return value
    raise argparse.ArgumentTypeError("expected a nonzero 64-bit CPU mask in decimal, octal (074) or hex (0x3c)")


def main():
    parser = argparse.ArgumentParser(description="Interleave two builds of guest_kernel_sync_contention_tests and compare medians")
    parser.add_argument("--base", required=True, type=Path)
    parser.add_argument("--change", required=True, type=Path)
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--affinity", type=parse_affinity_mask, metavar="MASK",
                        help="nonzero 64-bit CPU mask, e.g. 60, 074 or 0x3c for CPUs 2 through 5")
    parser.add_argument("--scale", type=int, default=1)
    parser.add_argument("--filter", default="")
    args = parser.parse_args()
    if args.runs < 1:
        parser.error("use at least one run")
    samples = {"base": [], "change": []}
    expected = None
    for pair in range(args.runs):
        arms = ("base", "change") if pair % 2 == 0 else ("change", "base")
        for arm in arms:
            executable = getattr(args, arm).resolve()
            try:
                rows = run(executable, args.affinity, args.scale, args.filter)
                shape = {name: set(metrics) for name, metrics in rows.items()}
                if expected is None:
                    expected = shape
                elif shape != expected:
                    raise ValueError(f"{executable}: scenario or metric set differs from the first baseline run")
            except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
                parser.exit(2, f"run {pair + 1}/{args.runs} {arm}: {error}\n")
            samples[arm].append(rows)
            print(f"run {pair + 1}/{args.runs} {arm} done", file=sys.stderr, flush=True)
    names = list(samples["base"][0])
    cpu = next((key for key in samples["base"][0][names[0]] if key.startswith("cpu_")), None)
    if cpu is None:
        parser.exit(2, f"benchmark output does not report a cpu_* metric for scenario {names[0]!r}\n")
    write_stdout(f"{'scenario':26} {'metric':12} {'base':>12} {'spread%':>8} {'change':>12} {'spread%':>8} {'pairs':>7} {'change/base':>11}\n")
    for name in names:
        for metric in ("wall_ns", cpu, "late_us_p50", "late_us_p99", "early"):
            if metric not in samples["base"][0][name]:
                continue
            before = [run[name][metric] for run in samples["base"]]
            after = [run[name][metric] for run in samples["change"]]
            ratios = [a / b for a, b in zip(after, before) if b]
            ratio = f"{statistics.median(ratios):11.3f}" if ratios else f"{'-':>11}"
            pairs = f"{len(ratios)}/{len(before)}"
            write_stdout(f"{name:26} {metric:12} {statistics.median(before):12.1f} {spread(before):8.1f} "
                         f"{statistics.median(after):12.1f} {spread(after):8.1f} {pairs:>7} {ratio}\n")


if __name__ == "__main__":
    main()
