import argparse
import errno
import json
import os
import sys
from pathlib import Path

from pad_input import BUTTONS, COMMAND_FILE_BYTES, MAX_SEQUENCE
from pad_timeline import compile_timeline, load_timeline


def preview(document, repeat=1, gap_ms=200, start_delay_ms=0, poll_interval_ms=None, button_names=False,
            byte_budget=False, at_ms=None, button_holds=False, annotate_events=False, timing_summary=False):
    query_at_ms = at_ms
    if poll_interval_ms is not None and (type(poll_interval_ms) is not int or poll_interval_ms <= 0):
        raise ValueError("poll_interval_ms must be a positive integer")
    compiled = compile_timeline(document, MAX_SEQUENCE, repeat, gap_ms, start_delay_ms)
    events = []
    idle_intervals = []
    previous_end = 0
    for line in compiled.splitlines()[1:]:
        at_ms, hold_ms, buttons, *axes = map(int, line.split())
        if at_ms > previous_end:
            idle_intervals.append({"start_ms": previous_end, "end_ms": at_ms})
        event = {"at_ms": at_ms, "hold_ms": hold_ms, "buttons": buttons}
        if button_names:
            event["button_names"] = [name for name, mask in BUTTONS.items() if mask and buttons & mask == mask]
        if axes:
            event["left_stick"], event["right_stick"] = axes[:2], axes[2:]
        events.append(event)
        previous_end = at_ms + hold_ms
    result = {"preview": True, "event_count": len(events), "duration_ms": events[-1]["at_ms"] + events[-1]["hold_ms"],
              "idle_intervals": idle_intervals, "events": events}
    if timing_summary:
        gaps = [{"start_ms": event["at_ms"] + event["hold_ms"], "end_ms": following["at_ms"],
                 "duration_ms": following["at_ms"] - event["at_ms"] - event["hold_ms"],
                 "previous_event_index": index, "next_event_index": index + 1}
                for index, (event, following) in enumerate(zip(events, events[1:]))
                if event["at_ms"] + event["hold_ms"] < following["at_ms"]]
        longest_gap = max(gaps, key=lambda gap: gap["duration_ms"]) if gaps else None
        result["timing_summary"] = {"initial_delay_ms": events[0]["at_ms"],
                                    "scheduled_hold_ms": sum(event["hold_ms"] for event in events),
                                    "between_event_idle_ms": sum(gap["duration_ms"] for gap in gaps),
                                    "longest_gap": longest_gap}
    if annotate_events:
        source_count = len(document["events"])
        for index, event in enumerate(events):
            event["iteration"] = index // source_count + 1
            event["source_index"] = index % source_count
    if query_at_ms is not None:
        if type(query_at_ms) is not int or query_at_ms < 0:
            raise ValueError("at_ms must be a non-negative integer")
        state = {"at_ms": query_at_ms, "state": "idle"}
        for index, event in enumerate(events):
            if event["at_ms"] <= query_at_ms < event["at_ms"] + event["hold_ms"]:
                state = {"at_ms": query_at_ms, "state": "event", "event_index": index,
                         "buttons": event["buttons"], "left_stick": event.get("left_stick", [128, 128]),
                         "right_stick": event.get("right_stick", [128, 128])}
                break
        result["timeline_state"] = state
    if byte_budget:
        encoded_bytes = len(compiled.encode("ascii"))
        result["byte_budget"] = {"encoded_bytes": encoded_bytes, "remaining_bytes": COMMAND_FILE_BYTES - encoded_bytes,
                                 "capacity_bytes": COMMAND_FILE_BYTES, "sequence_width": len(str(MAX_SEQUENCE))}
    if button_holds:
        active = {}
        longest = {}
        previous_end = None
        for event in events:
            if previous_end != event["at_ms"]:
                for name, duration in active.items():
                    longest[name] = max(longest.get(name, 0), duration)
                active.clear()
            held = {name for name, mask in BUTTONS.items() if mask and event["buttons"] & mask == mask}
            for name in tuple(active):
                if name not in held:
                    longest[name] = max(longest.get(name, 0), active.pop(name))
            for name in held:
                active[name] = active.get(name, 0) + event["hold_ms"]
            previous_end = event["at_ms"] + event["hold_ms"]
        for name, duration in active.items():
            longest[name] = max(longest.get(name, 0), duration)
        result["button_holds"] = [{"button": name, "longest_hold_ms": longest[name]} for name in BUTTONS if name in longest]
    if poll_interval_ms is not None:
        warnings = [
            {"kind": "hold", "event_index": index, "start_ms": event["at_ms"], "duration_ms": event["hold_ms"]}
            for index, event in enumerate(events) if event["hold_ms"] < poll_interval_ms
        ]
        warnings.extend(
            {"kind": "idle", "start_ms": gap["start_ms"], "duration_ms": gap["end_ms"] - gap["start_ms"]}
            for gap in idle_intervals if gap["end_ms"] - gap["start_ms"] < poll_interval_ms
        )
        warnings.sort(key=lambda warning: warning["start_ms"])
        result["poll_interval_ms"] = poll_interval_ms
        result["sampling_warnings"] = warnings
    return result


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="Validate and preview a controller timeline without accessing a controller command file.")
    parser.add_argument("timeline", type=Path)
    parser.add_argument("--repeat", type=int, default=1)
    parser.add_argument("--gap-ms", type=int, default=200)
    parser.add_argument("--start-delay-ms", type=int, default=0)
    parser.add_argument("--poll-interval-ms", type=int)
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--button-names", action="store_true", help="include decoded button names alongside numeric masks")
    parser.add_argument("--byte-budget", action="store_true", help="report encoded command bytes and remaining capacity")
    parser.add_argument("--at-ms", type=int, help="show the compiled timeline state at this timestamp")
    parser.add_argument("--button-holds", action="store_true", help="summarize the longest contiguous hold for each button")
    parser.add_argument("--annotate-events", action="store_true", help="include repetition and source-row attribution")
    parser.add_argument("--timing-summary", action="store_true", help="summarize scheduled holds and idle gaps")
    args = parser.parse_args(argv)
    try:
        document = load_timeline(args.timeline)
        result = preview(document, args.repeat, args.gap_ms, args.start_delay_ms, args.poll_interval_ms,
                         args.button_names, args.byte_budget, args.at_ms, args.button_holds, args.annotate_events,
                         args.timing_summary)
    except OSError as error:
        parser.exit(2, f"{parser.prog}: {error}\n")
    except (ValueError, RecursionError) as error:
        parser.exit(2, f"{parser.prog}: {args.timeline}: {error}\n")
    if args.json:
        output = json.dumps(result, indent=2) + "\n"
    else:
        idle = ", ".join(f"[{gap['start_ms']}, {gap['end_ms']})" for gap in result["idle_intervals"])
        lines = [f"Preview only: {result['event_count']} events, ending at {result['duration_ms']} ms. No controller command file was written.",
                 f"Idle intervals: {idle} ms." if idle else "Idle intervals: none.",
                 "at_ms hold_ms button_mask"]
        for event in result["events"]:
            sticks = f" left {event['left_stick']} right {event['right_stick']}" if "left_stick" in event else ""
            names = f" [{', '.join(event['button_names'])}]" if args.button_names else ""
            attribution = f" iteration {event['iteration']} source {event['source_index']}" if args.annotate_events else ""
            lines.append(f"{event['at_ms']} {event['hold_ms']} 0x{event['buttons']:x}{names}{sticks}{attribution}")
        if args.timing_summary:
            summary = result["timing_summary"]
            lines.append(f"Timing summary: {summary['initial_delay_ms']} ms initial delay, "
                         f"{summary['scheduled_hold_ms']} ms scheduled holds, "
                         f"{summary['between_event_idle_ms']} ms between events.")
            gap = summary["longest_gap"]
            if gap:
                lines.append(f"Longest between-event gap: {gap['duration_ms']} ms between events "
                             f"{gap['previous_event_index']} and {gap['next_event_index']} "
                             f"([{gap['start_ms']}, {gap['end_ms']}) ms).")
            else:
                lines.append("Longest between-event gap: none.")
        if args.poll_interval_ms is not None:
            lines.append(f"State-only polling every {args.poll_interval_ms} ms may miss these short intervals:")
            if result["sampling_warnings"]:
                for warning in result["sampling_warnings"]:
                    if warning["kind"] == "hold":
                        lines.append(f"event {warning['event_index']} at {warning['start_ms']} ms: {warning['duration_ms']} ms hold")
                    else:
                        end = warning["start_ms"] + warning["duration_ms"]
                        lines.append(f"idle [{warning['start_ms']}, {end}) ms: {warning['duration_ms']} ms")
            else:
                lines.append("No holds or idle intervals are shorter than the poll interval.")
        if args.byte_budget:
            budget = result["byte_budget"]
            lines.append(f"Command bytes: {budget['encoded_bytes']} used, {budget['remaining_bytes']} remaining "
                         f"of {budget['capacity_bytes']} (sequence width: {budget['sequence_width']} digits).")
        if args.at_ms is not None:
            state = result["timeline_state"]
            if state["state"] == "idle":
                lines.append(f"State at {args.at_ms} ms: idle (no scheduled event).")
            else:
                axes = f" left {state['left_stick']} right {state['right_stick']}"
                lines.append(f"State at {args.at_ms} ms: event {state['event_index']} "
                             f"0x{state['buttons']:x}{axes}.")
        if args.button_holds:
            holds = result["button_holds"]
            lines.append("Longest contiguous button holds: " +
                         (", ".join(f"{hold['button']} {hold['longest_hold_ms']} ms" for hold in holds) or "none") + ".")
        output = "\n".join(lines) + "\n"
    try:
        sys.stdout.write(output)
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
    return 0


if __name__ == "__main__":
    sys.exit(main())
