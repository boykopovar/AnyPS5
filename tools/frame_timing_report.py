#!/usr/bin/env python3
"""Rank the stages of an APS5_ENABLE_TIMING_LOG frame-timing.log by time per frame.

Each [FrameTiming] line carries inclusive per-stage metrics as name=(count,sum_ms,max_ms[,bytes]).
The report sums them over the frames whose flip completed in a window (seconds after the first frame)
and prints, per stage, milliseconds and calls per frame and microseconds per call.

usage: frame_timing_report.py LOG [--from S] [--to S] [--top N] [--match TEXT] [--json]
"""
import argparse
import json
import re
import sys

METRIC = re.compile(r' ((?:Async\.)?[A-Za-z0-9_:.\-]+)=\(([0-9]+),([0-9.]+),([0-9.]+)(?:,([0-9]+))?\)')
FLIP = re.compile(r' flip_complete_at_ms=([0-9.]+)')


def summarize(lines, start=0.0, end=None):
    first = None
    frames = 0
    stages = {}
    for line in lines:
        if not line.startswith('[FrameTiming]'):
            continue
        flip = FLIP.search(line)
        if flip is None:
            continue
        at = float(flip.group(1)) / 1000.0
        if first is None:
            first = at
        offset = at - first
        if offset < start or (end is not None and offset > end):
            continue
        frames += 1
        for name, count, total, maximum, size in METRIC.findall(line):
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


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('log')
    parser.add_argument('--from', dest='start', type=float, default=0.0, help='window start, seconds after the first frame')
    parser.add_argument('--to', dest='end', type=float, default=None, help='window end, seconds after the first frame')
    parser.add_argument('--top', type=int, default=30)
    parser.add_argument('--match', default=None, help='keep stages whose name contains this text')
    parser.add_argument('--json', action='store_true')
    args = parser.parse_args(argv)
    with open(args.log, encoding='utf-8', errors='replace') as handle:
        frames, rows = summarize(handle, args.start, args.end)
    if args.match is not None:
        rows = [row for row in rows if args.match in row['stage']]
    rows = rows[:args.top]
    if args.json:
        json.dump({'frames': frames, 'stages': rows}, sys.stdout, indent=2)
        sys.stdout.write('\n')
        return 0 if frames else 1
    print(f'{frames} frames')
    for row in rows:
        print(f"{row['ms_per_frame']:9.3f} ms/frame {row['calls_per_frame']:9.1f} calls/frame {row['us_per_call']:9.2f} us/call  {row['stage']}")
    return 0 if frames else 1


if __name__ == '__main__':
    sys.exit(main())
