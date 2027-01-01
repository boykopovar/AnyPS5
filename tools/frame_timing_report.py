#!/usr/bin/env python3
import argparse
from decimal import Decimal, InvalidOperation
import errno
import heapq
import json
import math
import os
import re
import sys

METRIC = re.compile(r' ((?:Async\.)?[A-Za-z0-9_:.\-]+)=\(([0-9]+),([0-9.]+),([0-9.]+)(?:,([0-9]+))?\)(?=\s|$)')
FLIP = re.compile(r' flip_complete_at_ms=(\S*)')
FLIP_INTERVAL = re.compile(r' flip_interval_ms=(\S*)')
FRAME_FIELDS = re.compile(r' (frame|output)=([0-9]+)(?=\s|$)')


def record_outlier(heap, limit, line_number, line, offset, metrics):
    match = FLIP_INTERVAL.search(line)
    if match is None:
        return
    try:
        interval = Decimal(match.group(1))
        interval_ms = float(interval)
        if not math.isfinite(interval_ms) or interval < 0:
            raise ValueError
    except (InvalidOperation, ValueError):
        raise ValueError(f'line {line_number}: invalid flip_interval_ms') from None
    key = (interval, -line_number)
    if len(heap) == limit and key <= heap[0][:2]:
        return
    fields = {name: int(value) for name, value in FRAME_FIELDS.findall(line)}
    stages = [
        {'stage': name, 'calls': int(count), 'total_ms': float(total), 'max_ms': float(maximum)}
        for name, count, total, maximum, _ in metrics
    ]
    stages.sort(key=lambda stage: (-stage['total_ms'], stage['stage']))
    entry = (*key, {
        'frame': fields.get('frame'),
        'output': fields.get('output'),
        'line': line_number,
        'offset_s': float(offset),
        'interval_ms': interval_ms,
        'stages': stages,
    })
    if len(heap) == limit:
        heapq.heapreplace(heap, entry)
    else:
        heapq.heappush(heap, entry)


def summarize(lines, start=0.0, end=None, *, outlier_limit=None, output_handle=None):
    start = Decimal(str(start))
    if end is not None:
        end = Decimal(str(end))
    first = None
    frames = 0
    stages = {}
    outliers = []
    for line_number, line in enumerate(lines, 1):
        if not line.startswith('[FrameTiming]'):
            continue
        if not line.endswith('\n'):
            print(f'warning: line {line_number}: skipped unterminated frame timing record', file=sys.stderr)
            continue
        flip = FLIP.search(line)
        if flip is None:
            continue
        if not re.fullmatch(r'[0-9]+(?:\.[0-9]*)?|\.[0-9]+', flip.group(1)):
            raise ValueError(f'line {line_number}: invalid flip_complete_at_ms')
        at = Decimal(flip.group(1))
        if first is None:
            first = at
        offset = (at - first) / 1000
        if offset < start or (end is not None and offset > end):
            continue
        if output_handle is not None:
            fields = dict(FRAME_FIELDS.findall(line))
            if 'output' not in fields or int(fields['output']) != output_handle:
                continue
        frames += 1
        metrics = METRIC.findall(line)
        if len(metrics) != line.count('=('):
            raise ValueError(f'line {line_number}: malformed frame timing metric')
        if outlier_limit:
            record_outlier(outliers, outlier_limit, line_number, line, offset, metrics)
        for name, count, total, maximum, size in metrics:
            stage = stages.get(name)
            if stage is None:
                stage = stages[name] = {'count': 0, 'total_ms': 0.0, 'max_ms': 0.0, 'bytes': 0}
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
    report = {'frames': frames, 'stages': rows}
    if output_handle is not None:
        report['output'] = output_handle
    if outlier_limit is not None:
        report['outliers'] = [entry[2] for entry in sorted(outliers, reverse=True)]
    return report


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
    parser.add_argument('--output-handle', type=int, metavar='HANDLE',
                        help='only include flips with this decimal output handle, keeping the original time origin')
    parser.add_argument('--top', type=int, default=30)
    parser.add_argument('--match', default=None, help='keep stages whose name contains this text')
    parser.add_argument('--outliers', type=int, metavar='N', help='also show the N longest logged flip intervals')
    parser.add_argument('--json', action='store_true')
    args = parser.parse_args(normalized)
    if args.output_handle is not None and not 0 <= args.output_handle <= 0xffffffff:
        parser.error("--output-handle must be between 0 and 4294967295")
    if args.top < 0:
        parser.error("--top must be non-negative")
    if args.outliers is not None and args.outliers < 1:
        parser.error("--outliers must be positive")
    if args.end is not None and args.end < args.start:
        parser.error("--to must be greater than or equal to --from")
    try:
        with open(args.log, encoding='utf-8-sig', errors='replace') as handle:
            report = summarize(handle, args.start, args.end, outlier_limit=args.outliers,
                               output_handle=args.output_handle)
    except OSError as error:
        parser.error(f"{args.log}: {error.strerror or error}")
    except (ValueError, InvalidOperation) as error:
        parser.error(f"{args.log}: invalid frame timing data: {error}")
    outliers = report.get('outliers', [])
    for section in (report, *outliers):
        rows = section['stages']
        if args.match is not None:
            rows = [row for row in rows if args.match in row['stage']]
        section['stages'] = rows[:args.top]
    try:
        if args.json:
            json.dump(report, sys.stdout, indent=2)
            sys.stdout.write('\n')
        else:
            selection = '' if args.output_handle is None else f' on output {args.output_handle}'
            print(f"{report['frames']} frames{selection}")
            for row in report['stages']:
                print(f"{row['ms_per_frame']:9.3f} ms/frame {row['calls_per_frame']:9.1f} calls/frame {row['us_per_call']:9.2f} us/call  {row['stage']}")
            if args.outliers is not None:
                print(f'\n{len(outliers)} longest logged flip intervals')
                for outlier in outliers:
                    frame = '-' if outlier['frame'] is None else outlier['frame']
                    output = '-' if outlier['output'] is None else outlier['output']
                    print(f"{outlier['interval_ms']:9.3f} ms at +{outlier['offset_s']:.3f} s  "
                          f"frame={frame} output={output} line={outlier['line']}")
                    for row in outlier['stages']:
                        print(f"  {row['total_ms']:9.3f} ms total {row['max_ms']:9.3f} ms max "
                              f"{row['calls']:6d} calls  {row['stage']}")
        sys.stdout.flush()
    except OSError as error:
        if not (isinstance(error, BrokenPipeError) or (sys.platform == 'win32' and error.errno == errno.EINVAL)):
            parser.error(str(error))
        devnull = os.open(os.devnull, os.O_WRONLY)
        try:
            os.dup2(devnull, sys.stdout.fileno())
        finally:
            os.close(devnull)
    return 0 if report['frames'] else 1


if __name__ == '__main__':
    sys.exit(main())
