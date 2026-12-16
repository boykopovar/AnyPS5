"""Read AJM and AudioOut stderr from one run.

--callbacks accepts ordered JSON lines for a single output stream. Fields
are time_ms, rate, frames, queued_frames and optional audio_pts_ms,
video_pts_ms, underrun, overrun, silent and first_sample (absolute index).
Zero queue depth or a long callback gap alone does not prove an underrun.
Device warnings are sampled. Counts refer to observed lines only.
"""

import argparse
import json
import math
import re
from collections import Counter, defaultdict
from pathlib import Path


def telemetry(rows):
    previous = None
    longest = 0
    late = 0
    frames = depth = count = 0
    last_av = peak_av = None
    flags = Counter()
    for row in rows:
        for key in ("rate", "frames", "queued_frames", "first_sample"):
            if key == "first_sample" and key not in row:
                continue
            if type(row[key]) is not int or row[key] < int(key == "rate"):
                raise ValueError("invalid " + key)
        for key in ("time_ms", "audio_pts_ms", "video_pts_ms"):
            if key == "time_ms" or key in row:
                if type(row[key]) not in (int, float) or not math.isfinite(row[key]):
                    raise ValueError("invalid " + key)
        for key in ("underrun", "overrun", "silent"):
            if key in row:
                if type(row[key]) is not bool:
                    raise ValueError("invalid " + key)
                flags[key] += row[key]
        if previous is not None:
            gap = row["time_ms"] - previous["time_ms"]
            if not math.isfinite(gap):
                raise ValueError("invalid callback gap")
            if gap < 0:
                raise ValueError("callbacks out of order")
            longest = max(longest, gap)
            late += gap > previous["frames"] * 1000 / previous["rate"]
            if "first_sample" in row and "first_sample" in previous:
                delta = row["first_sample"] - previous["first_sample"] - previous["frames"]
                flags["skipped_indices"] += max(delta, 0)
                flags["backward_indices"] += max(-delta, 0)
        if "audio_pts_ms" in row and "video_pts_ms" in row:
            last_av = row["audio_pts_ms"] - row["video_pts_ms"]
            if not math.isfinite(last_av):
                raise ValueError("invalid A/V difference")
            peak_av = abs(last_av) if peak_av is None else max(peak_av, abs(last_av))
        depth += row["queued_frames"] * 1000 / row["rate"]
        if not math.isfinite(depth):
            raise ValueError("invalid accumulated queue depth")
        frames += row["frames"]
        count += 1
        previous = row
    return dict(callbacks=count, frames=frames, observed=flags, mean_queue_ms=depth / count if count else None,
                longest_gap_ms=longest if count > 1 else None, gaps_over_period=late,
                last_av_ms=last_av, peak_abs_av_ms=peak_av)


def analyze_audio(lines):
    decoders = defaultdict(Counter)
    ports = defaultdict(Counter)
    conversions = Counter()
    for line in lines:
        job = re.match(r"\[ajm\] instance (\d+) (?:(\w+) )?run flags .*?-> (.*)", line)
        if job:
            instance, codec, result = job.groups()
            row = decoders[instance + "/" + (codec or "unspecified")]
            row["jobs"] += 1
            status = re.search(r"result (0x[0-9a-fA-F]+)", result)
            if status:
                row["nonzero_results"] += int(status[1], 16) != 0
            produced = re.search(r"produced (\d+)", result)
            if produced:
                row["bytes"] += int(produced[1])
                row["empty_outputs"] += int(produced[1]) == 0
            conversion = re.search(r"(\d+ -> \d+ Hz)", result)
            if conversion:
                conversions[conversion[1]] += 1
        port = re.match(r"\[audioout\] port (\d+): (.*)", line)
        if port:
            row = ports[port[1]]
            text = port[2]
            opened = re.search(r"(\d+) samples at (\d+) Hz", text)
            if opened:
                row.update(opens=1)
                row["last_rate"] = int(opened[2])
                row["last_grain"] = int(opened[1])
            stalled = re.search(r"did not drain in (\d+) ms; discarded (\d+) queued bytes", text)
            if stalled:
                row["stall_reports"] += 1
                row["discarded_bytes"] += int(stalled[2])
                row["max_drain_timeout_ms"] = max(row["max_drain_timeout_ms"], int(stalled[1]))
            if "did not reopen" in text or "SDL audio is unavailable" in text:
                row["device_failure_reports"] += 1
    return dict(decoders=decoders, ports=ports, conversions=conversions)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--callbacks", type=Path)
    args = parser.parse_args()
    try:
        with args.log.open(encoding="utf-8-sig", errors="replace") as source:
            result = analyze_audio(source)
        if args.callbacks:
            with args.callbacks.open(encoding="utf-8") as source:
                result["output"] = telemetry(map(json.loads, source))
        print(json.dumps(result, indent=2))
    except (OSError, ValueError, TypeError, KeyError, AttributeError, OverflowError, RecursionError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
