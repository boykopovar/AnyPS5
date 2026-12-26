import argparse
import json
import stat
import sys
from pathlib import Path

from pad_input import MAX_SEQUENCE, button_mask, format_pulse, next_sequence, write_stdout


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="Print a controller pulse without modifying its command file")
    parser.add_argument("path", type=Path)
    parser.add_argument("button", type=button_mask, nargs="?")
    parser.add_argument("--sequence", type=int, help="preview without a command destination")
    parser.add_argument("--hold-ms", type=int, default=300)
    parser.add_argument("--left-stick", type=int, nargs=2, metavar=("X", "Y"))
    parser.add_argument("--right-stick", type=int, nargs=2, metavar=("X", "Y"))
    parser.add_argument("--touch", type=int, nargs=4, metavar=("X", "Y", "ID", "ACTIVE"))
    parser.add_argument("--json", action="store_true", help="print a lossless JSON preview")
    args = parser.parse_args(argv)
    path = None
    if args.sequence is not None:
        if args.button is not None:
            parser.error("a destination cannot be combined with --sequence")
        try:
            button = button_mask(str(args.path))
        except argparse.ArgumentTypeError:
            parser.error("a destination cannot be combined with --sequence")
        if not 1 <= args.sequence <= MAX_SEQUENCE:
            parser.error(f"--sequence must be between 1 and {MAX_SEQUENCE}")
        sequence = args.sequence
    else:
        if args.button is None:
            parser.error("provide a command destination and button, or use --sequence with a button")
        path = args.path
        button = args.button
    if not 1 <= args.hold_ms <= 5000:
        parser.error("--hold-ms must be between 1 and 5000")
    sticks = []
    if args.left_stick is not None or args.right_stick is not None:
        sticks = (args.left_stick or [128, 128]) + (args.right_stick or [128, 128])
        if any(not 0 <= value <= 255 for value in sticks):
            parser.error("stick axes must be between 0 and 255")
    touch = None
    if args.touch is not None:
        if any(not 0 <= value <= limit for value, limit in zip(args.touch, (1919, 1079, 127, 1))):
            parser.error("invalid touch coordinates, ID or active flag")
        touch = args.touch
    if path is not None:
        try:
            path = path.resolve() if path.is_symlink() else path
            if path.is_symlink():
                parser.error(f"symbolic link loop: {args.path}")
            parent = path.parent
            if not parent.is_dir():
                parser.error(f"directory does not exist: {parent}")
            try:
                mode = path.stat().st_mode
            except FileNotFoundError:
                mode = None
            if mode is not None and not stat.S_ISREG(mode):
                parser.error(f"{args.path}: controller command must be a regular file")
            sequence = next_sequence(path)
        except (OSError, RuntimeError, ValueError) as error:
            parser.error(str(error))
    if args.json:
        preview = {"sequence": str(sequence), "button_mask": button, "hold_ms": args.hold_ms}
        if sticks:
            preview["left_stick"] = sticks[:2]
            preview["right_stick"] = sticks[2:]
        if args.touch is not None:
            x, y, contact_id, active = args.touch
            preview["touch"] = {"x": x, "y": y, "id": contact_id, "active": bool(active)}
        output = json.dumps(preview)
    else:
        output = format_pulse(sequence, button, args.hold_ms, sticks or None, touch)
    write_stdout(output + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
