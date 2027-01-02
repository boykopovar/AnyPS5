import argparse
import errno
import io
import json
import math
import os
from pathlib import Path
import sys

import diagnostic_engine as engine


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


class Parser(argparse.ArgumentParser):
    def error(self, message):
        raise engine.DiagnosticError(2, message)


def arguments(argv):
    parser = Parser(description="Inspect local AnyPS5 captures. Reports are JSON by default.")
    parser.add_argument("--version", action="version", version="AnyPS5 Diagnostics 1")
    commands = parser.add_subparsers(dest="command", required=True)
    for name in engine.COMMANDS:
        sub = commands.add_parser(name, allow_abbrev=False)
        if name == "gui":
            continue
        sub.add_argument("--json", action="store_true", help="emit one JSON document (default)")
        sub.add_argument("--compact", action="store_true")
        if name != "timeline":
            sub.add_argument("--sanitize", action="store_true")
        sub.add_argument("--output", type=Path, required=name in ("timeline", "capture", "readiness"),
                         help="new capture directory, new HTML timeline or new JSON file")
        if name in ("aggregate", "evidence"):
            sub.add_argument("path", type=Path)
            sub.add_argument("--top", type=int, default=10)
            if name == "aggregate":
                sub.add_argument("--group-by", choices=("function", "library", "finding"), default="function")
                sub.add_argument("--rank-by", choices=("titles", "runs", "calls"), default="titles")
                sub.add_argument("--full", action="store_true", help="include all groups and reusable evidence")
            else:
                selector = sub.add_mutually_exclusive_group(required=True)
                selector.add_argument("--finding")
                selector.add_argument("--group")
        if name == "history":
            sub.add_argument("paths", nargs="+", type=Path, help="same title, oldest first")
        if name == "guide":
            mode = sub.add_mutually_exclusive_group()
            mode.add_argument("topic", nargs="?", choices=engine.WORKFLOWS, help="focus on one investigation")
            mode.add_argument("--full", action="store_true", help="expand all workflows")
            sub.add_argument("--input", type=Path, help="suggest checks from a local artifact or run directory")
            sub.add_argument("--against", type=Path, help="check comparison with a second run")
            sub.add_argument("--top", type=int, default=5, help="maximum finding and error references")
            sub.add_argument("--budget-ms", type=float, help="target frame interval for timing checks")
            sub.set_defaults(thread=[], address=None, length="1")
        if name == "list":
            sub.add_argument("--additional", action="store_true")
        if name in ("capture", "readiness"):
            sub.add_argument("--exe", type=Path, required=True)
            sub.add_argument("--cwd", type=Path)
            sub.add_argument("--arg", action="append", default=[], help="repeat --arg=VALUE for each argument")
            sub.add_argument("--profile", choices=engine.PROFILES, default="performance")
            sub.add_argument("--duration", type=int, default=30, help="seconds or frames")
            sub.add_argument("--delay", type=int, default=0, help="seconds or frames")
            sub.add_argument("--timeout", type=float, default=120, help="wall seconds before terminating launched process")
            if name == "capture":
                sub.add_argument("--cancel-file", type=Path, help="create to terminate launched process")
        if name in ("analyze", "summary", "findings", "compare", "timeline"):
            sub.add_argument("path", type=Path)
            sub.add_argument("--thread", action="append", default=[])
        if name in ("analyze", "summary", "findings", "compare"):
            sub.add_argument("--address")
            sub.add_argument("--length")
            sub.add_argument("--top", type=int, default=10)
            sub.add_argument("--budget-ms", type=float)
            if name != "summary":
                sub.add_argument("--full", action="store_true")
            else:
                sub.set_defaults(full=False)
            if name == "compare":
                sub.add_argument("after", type=Path)
            else:
                sub.add_argument("--severity", choices=["medium", "high"])
                sub.add_argument("--finding")
                sub.set_defaults(section=None)
                if name == "analyze":
                    sub.add_argument("--section", choices=engine.SECTIONS)
    options = parser.parse_args(argv)
    if options.command in ("analyze", "summary", "findings", "compare"):
        if options.length is None:
            options.length = "1"
        elif options.address is None:
            parser.error("--length needs --address")
        if options.address is not None:
            import memory_trace_address as memory
            try:
                memory.parse_range(options.address, options.length)
            except ValueError as error:
                parser.error(str(error))
    if options.command == "guide":
        if options.against and (not options.input or options.topic not in (None, "compare")):
            parser.error("--against needs --input and the compare topic or no topic")
        if options.budget_ms is not None and not options.input and not options.topic and not options.full:
            parser.error("--budget-ms needs a topic, --full or --input")
    for name in ("timeout", "budget_ms", "top", "duration"):
        value = getattr(options, name, None)
        if value is not None and (value <= 0 or not math.isfinite(value)):
            parser.error(f"{name} must be finite and positive")
    if getattr(options, "delay", 0) < 0:
        parser.error("delay must be nonnegative")
    return options


def execute(options):
    if options.command == "readiness":
        return engine.check_readiness(options)
    if options.command == "guide":
        return engine.diagnostic_guide(options)
    if options.command in ("aggregate", "history", "evidence"):
        import diagnostic_history as history
        return {"aggregate": history.aggregate_runs, "history": history.compare_series,
                "evidence": history.evidence_index}[options.command](options)
    if options.command == "doctor":
        return {**engine.capabilities(), "integrations": [
            engine.registry_entry(engine.ROOT / (name + ".py")) for name in engine.TOOLS]}
    if options.command == "capabilities":
        return engine.capabilities()
    if options.command in ("list", "discover"):
        return engine.discover_diagnostics(getattr(options, "additional", False))
    if options.command == "capture":
        return engine.launch_capture(options)
    if options.command == "timeline":
        return engine.timeline(options)
    result = engine.analyze_capture(options.path, options)
    if options.command == "compare":
        comparison = engine.compare_captures(result, engine.analyze_capture(options.after, options))
        return comparison if options.full else engine.bounded(comparison, options.top)
    return engine.report_view(result, options)


def diagnostics_main(argv):
    try:
        options = arguments(argv)
        if options.command == "gui":
            import diagnostics_gui
            diagnostics_gui.diagnostics_gui()
            return 0
        result = {"schema_version": 1, "status": "complete", "errors": [], **execute(options)}
        if options.command == "guide" and options.sanitize:
            result["errors"] = engine.sanitize(result["errors"])
        elif getattr(options, "sanitize", False):
            result = engine.sanitize(result)
        compact = options.compact or options.command == "summary"
        text = json.dumps(result, allow_nan=False, sort_keys=True, indent=None if compact else 2,
                          separators=(",", ":") if compact else None)
        if options.output and options.command not in ("capture", "timeline", "readiness"):
            with options.output.open("x", encoding="utf8") as stream:
                print(text, file=stream)
        write_stdout(text + "\n")
        return 7 if result["status"] == "incomplete" else 0
    except (Exception, KeyboardInterrupt) as error:
        code = 6 if isinstance(error, KeyboardInterrupt) else 4 if isinstance(error, ImportError) else 3
        if isinstance(error, engine.DiagnosticError):
            code = error.code
        message = str(error) or type(error).__name__
        if "--sanitize" in argv:
            message = engine.sanitize(message)
        write_stdout(json.dumps({"schema_version": 1, "status": "error", "errors": [{"code": code, "message": message}]}) + "\n")
        return code


if __name__ == "__main__":
    sys.exit(diagnostics_main(sys.argv[1:]))
