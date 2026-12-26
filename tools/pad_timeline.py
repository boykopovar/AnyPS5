import argparse
import errno
import io
import json
import os
import stat
from pathlib import Path
import sys
import tempfile

from pad_input import BUTTONS, COMMAND_FILE_BYTES, MAX_SEQUENCE, next_sequence, replace_command


def load_timeline(path):
    def unique_fields(pairs):
        fields = {}
        for name, value in pairs:
            if name in fields:
                raise ValueError(f"duplicate timeline field {name!r}")
            fields[name] = value
        return fields

    return json.loads(path.read_text(encoding="utf-8-sig"), object_pairs_hook=unique_fields)


def integer(value, field, minimum, maximum):
    if type(value) is not int or not minimum <= value <= maximum:
        raise ValueError(f"{field} must be an integer between {minimum} and {maximum}")
    return value


def compile_timeline(document, sequence, repeat=1, gap_ms=200, start_delay_ms=0):
    integer(sequence, "sequence", 1, MAX_SEQUENCE)
    integer(repeat, "repeat", 1, MAX_SEQUENCE)
    integer(gap_ms, "gap_ms", 0, 3600000)
    integer(start_delay_ms, "start_delay_ms", 0, 3600000)
    if not isinstance(document, dict) or set(document) != {"version", "events"}:
        raise ValueError("timeline must contain version and events")
    if type(document["version"]) is not int or document["version"] != 1:
        raise ValueError("unsupported timeline version")
    source = document["events"]
    if not isinstance(source, list) or not source:
        raise ValueError("timeline must contain at least one event")
    events = []
    previous_end = 0
    previous_event = None
    for index, event in enumerate(source):
        prefix = f"events[{index}]"
        if not isinstance(event, dict) or not {"at_ms", "hold_ms", "buttons"} <= set(event) <= {"at_ms", "hold_ms", "buttons", "left_stick", "right_stick"}:
            raise ValueError(f"{prefix} must contain at_ms, hold_ms and buttons, and may contain left_stick and right_stick")
        start = integer(event["at_ms"], f"{prefix}.at_ms", 0, 3600000)
        duration = integer(event["hold_ms"], f"{prefix}.hold_ms", 1, 5000)
        end = start + duration
        if start < previous_end:
            previous_index, previous_start, previous_event_end = previous_event
            if end <= previous_start:
                raise ValueError(f"{prefix} [{start}, {end}) ms starts before events[{previous_index}] "
                                 f"[{previous_start}, {previous_event_end}) ms")
            conflict = min(end, previous_event_end) - max(start, previous_start)
            raise ValueError(f"{prefix} [{start}, {end}) ms overlaps events[{previous_index}] "
                             f"[{previous_start}, {previous_event_end}) ms by {conflict} ms")
        if end > 3600000:
            raise ValueError(f"one-hour limit is 3600000 ms; {prefix} ends at {end} ms")
        names = event["buttons"]
        if not isinstance(names, list) or not all(isinstance(name, str) and name in BUTTONS for name in names):
            raise ValueError(f"{prefix}.buttons must be a list of known button names")
        if len(set(names)) != len(names):
            raise ValueError(f"{prefix}.buttons must not contain duplicate button names")
        if "release" in names and len(names) != 1:
            raise ValueError(f"{prefix}: release cannot be combined with another button")
        buttons = 0
        for name in names:
            buttons |= BUTTONS[name]
        axes = ""
        if "left_stick" in event or "right_stick" in event:
            for stick in ("left_stick", "right_stick"):
                position = event.get(stick, [128, 128])
                if not isinstance(position, list) or len(position) != 2:
                    raise ValueError(f"{prefix}.{stick} must be [x, y]")
                axes += "".join(f" {integer(axis, f'{prefix}.{stick}', 0, 255)}" for axis in position)
        events.append((start, duration, buttons, axes))
        previous_end = end
        previous_event = (index, start, end)
    period = previous_end + gap_ms

    def render(repetitions):
        rows = [f"APS5_PAD_TIMELINE 1 {sequence} {len(events) * repetitions}"]
        for iteration in range(repetitions):
            rows.extend(f"{start + start_delay_ms + iteration * period} {duration} {buttons}{axes}"
                        for start, duration, buttons, axes in events)
        return "\n".join(rows) + "\n"

    max_repeat = min(4096 // len(events), (3600000 - start_delay_ms - previous_end) // period + 1)
    if max_repeat > 0:
        lowest, highest = 0, max_repeat + 1
        while highest - lowest > 1:
            candidate = (lowest + highest) // 2
            if len(render(candidate).encode("ascii")) <= COMMAND_FILE_BYTES:
                lowest = candidate
            else:
                highest = candidate
        max_repeat = lowest
    else:
        max_repeat = 0
    if repeat > max_repeat:
        raise ValueError(f"repeat {repeat} exceeds timeline limits; largest legal repeat is {max_repeat} at gap_ms {gap_ms}")
    return render(repeat)


def queue_timeline(path, text):
    metadata = None
    if os.name == "posix":
        try:
            metadata = path.stat()
        except FileNotFoundError:
            pass
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", newline="\n", dir=path.parent, delete=False) as output:
            temporary = Path(output.name)
            if metadata is not None:
                if os.geteuid() == 0:
                    os.fchown(output.fileno(), metadata.st_uid, metadata.st_gid)
                os.fchmod(output.fileno(), stat.S_IMODE(metadata.st_mode))
            output.write(text)
        replace_command(temporary, path)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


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
    parser = argparse.ArgumentParser(description="Queue a timed controller button sequence for APS5_PAD_INPUT_FILE.")
    parser.add_argument("timeline", type=Path)
    parser.add_argument("path", type=Path)
    parser.add_argument("--repeat", type=int, default=1)
    parser.add_argument("--gap-ms", type=int, default=200)
    parser.add_argument("--start-delay-ms", type=int, default=0)
    args = parser.parse_args(argv)
    try:
        path = args.path
        if path.is_symlink():
            try:
                path = path.resolve()
            except RuntimeError as error:
                raise ValueError(f"symbolic link loop: {args.path}") from error
            if path.is_symlink():
                raise ValueError(f"symbolic link loop: {args.path}")
        if os.path.realpath(args.timeline) == os.path.realpath(path) or (path.exists() and os.path.samefile(args.timeline, path)):
            raise ValueError("the command file must be separate from the timeline JSON")
        if path.is_dir():
            raise ValueError(f"{args.path} is a directory")
        if not path.parent.is_dir():
            raise ValueError(f"directory does not exist: {path.parent}")
        document = load_timeline(args.timeline)
        text = compile_timeline(document, next_sequence(path), args.repeat, args.gap_ms, args.start_delay_ms)
        queue_timeline(path, text)
    except (OSError, ValueError, RecursionError) as error:
        parser.exit(2, f"pad_timeline: {error}\n")
    write_stdout(f"Queued {len(text.splitlines()) - 1} timed events in {args.path}\n")


if __name__ == "__main__":
    main()
