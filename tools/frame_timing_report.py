#!/usr/bin/env python3
import argparse
from decimal import Decimal, InvalidOperation
import errno
import json
import os
import re
import sys

METRIC = re.compile(r' ((?:Async\.)?[A-Za-z0-9_:.\-]+)=\(([0-9]+),([0-9.]+),([0-9.]+)(?:,([0-9]+))?\)')
FLIP = re.compile(r' flip_complete_at_ms=([0-9.]+)')


def summarize(lines, start=0.0, end=None):
    start = Decimal(str(start))
    if end is not None:
        end = Decimal(str(end))
    first = None
    frames = 0
    stages = {}
    for line_number, line in enumerate(lines, 1):
        if not line.startswith('[FrameTiming]'):
            continue
        if not line.endswith('\n'):
            print(f'warning: line {line_number}: skipped unterminated frame timing record', file=sys.stderr)
            continue
        flip = FLIP.search(line)
        if flip is None:
            continue
        at = Decimal(flip.group(1))
        if first is None:
            first = at
        offset = (at - first) / 1000
        if offset < start or (end is not None and offset > end):
            continue
        frames += 1
        metrics = METRIC.findall(line)
        if len(metrics) != line.count('=('):
            raise ValueError(f'line {line_number}: malformed frame timing metric')
        for name, count, total, maximum, size in metrics:
            stage = stages.setdefault(name, {'count': 0, 'total_ms': 0.0, 'max_ms': 0.0, 'bytes': 0})
            stage['count'] += int(count)
            stage['total_ms'] += float(total)
            stage['max_ms'] = max(stage['max_ms'], float(maximum))
            stage['bytes'] += int(size or 0)
    rows = []
    for name, stage in stages.items():
        rows.append({
            'stage': name,
            'ms_per_frame': stage['total_ms'] / frames if frames else 0.0,
            'calls_per_frame': stage['count'] / frames if frames else 0.0,
            'us_per_call': 1000.0 * stage['total_ms'] / stage['count'] if stage['count'] else 0.0,
            'max_ms': stage['max_ms'],
            'bytes': stage['bytes'],
        })
    rows.sort(key=lambda row: (-row['ms_per_frame'], row['stage']))
    return frames, rows


def window_bound(value):
    try:
        bound = Decimal(value)
    except InvalidOperation:
        raise argparse.ArgumentTypeError('expected a decimal number of seconds') from None
    if not bound.is_finite():
        raise argparse.ArgumentTypeError('expected a decimal number of seconds')
    return bound


def main(argv=None):
    arguments = list(sys.argv[1:] if argv is None else argv)
    normalized = []
    index = 0
    while index < len(arguments):
        option = arguments[index]
        if (option in ('--from', '--to') and index + 1 < len(arguments)
                and arguments[index + 1].lower() in ('-inf', '-infinity', '-nan')):
            normalized.append(f'{option}={arguments[index + 1]}')
            index += 2
            continue
        normalized.append(option)
        index += 1
    parser = argparse.ArgumentParser(description='Rank the stages of an APS5_ENABLE_TIMING_LOG frame-timing.log by milliseconds per frame over a window of flips.')
    parser.add_argument('log')
    parser.add_argument('--from', dest='start', type=window_bound, default='0', help='window start, seconds after the first logged flip')
    parser.add_argument('--to', dest='end', type=window_bound, default=None, help='window end, seconds after the first logged flip')
    parser.add_argument('--top', type=int, default=30)
    parser.add_argument('--match', default=None, help='keep stages whose name contains this text')
    parser.add_argument('--json', action='store_true')
    args = parser.parse_args(normalized)
    if args.top < 0:
        parser.error("--top must be non-negative")
    if args.end is not None and args.end < args.start:
        parser.error("--to must be greater than or equal to --from")
    try:
        with open(args.log, encoding='utf-8', errors='replace') as handle:
            frames, rows = summarize(handle, args.start, args.end)
    except OSError as error:
        parser.error(f"{args.log}: {error.strerror or error}")
    except (ValueError, InvalidOperation) as error:
        parser.error(f"{args.log}: invalid frame timing data: {error}")
    if args.match is not None:
        rows = [row for row in rows if args.match in row['stage']]
    rows = rows[:args.top]
    try:
        if args.json:
            json.dump({'frames': frames, 'stages': rows}, sys.stdout, indent=2)
            sys.stdout.write('\n')
        else:
            print(f'{frames} frames')
            for row in rows:
                print(f"{row['ms_per_frame']:9.3f} ms/frame {row['calls_per_frame']:9.1f} calls/frame {row['us_per_call']:9.2f} us/call  {row['stage']}")
        sys.stdout.flush()
    except OSError as error:
        if not (isinstance(error, BrokenPipeError) or (sys.platform == 'win32' and error.errno == errno.EINVAL)):
            parser.error(str(error))
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            os.dup2(devnull, sys.stdout.fileno())
        finally:
            os.close(devnull)
    return 0 if frames else 1


if __name__ == '__main__':
    sys.exit(main())
