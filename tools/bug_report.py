import codecs
import argparse
from contextlib import suppress
import ctypes
import errno
from functools import lru_cache
import getpass
import io
from io import BytesIO, TextIOWrapper
import json
import os
import platform
from pathlib import Path
import re
import socket
import sys
import zipfile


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

from performance_compare import unique_json_object


IPV4_OCTET = r"(?!25[6-9]|2[6-9][0-9]|[3-9][0-9]{2})\d{1,3}"
IPV4 = re.compile(rf"\b(?:{IPV4_OCTET}\.){{3}}{IPV4_OCTET}\b")

CONTROLLER_SERIAL_NAME = re.compile(r"ANYPS5_PAD_PLAYER_[0-9]+_SERIAL")
CONTROLLER_SERIAL_LINE = re.compile(r"(Pad: SDL controller [0-9]+ serial: )(?!<unavailable>\r?$)[^\r\n]+", re.MULTILINE)

APPEND_MARKER = re.compile(rb"\[log\] ANYPS5_LOG_FILE: appending to this file, process [0-9]+\n")


class AmbiguousLogEncoding(ValueError):
    pass


@lru_cache
def short_path(path):
    if sys.platform != "win32" or path[1:2] != ":":
        return path
    buffer = ctypes.create_unicode_buffer(32768)
    return buffer.value if ctypes.windll.kernel32.GetShortPathNameW(path, buffer, len(buffer)) else path


def redact(text, *, home, user, host):
    text = CONTROLLER_SERIAL_LINE.sub(r"\1<serial>", text)
    windows_home = re.match(r"^(?:[a-zA-Z]:[\\/]|\\\\)", home or "") is not None
    if home and len(home) >= 3:
        if windows_home:
            for path in dict.fromkeys((home, short_path(home))):
                parts = re.split(r"[\\/]", path.rstrip("\\/"))
                pattern = r"[\\/]".join(re.escape(part) for part in parts)
                text = re.sub(pattern + r"(?![\w-]|\.+[\w-])", "~", text, flags=re.IGNORECASE)
        elif home.rstrip("/"):
            text = re.sub(re.escape(home.rstrip("/")) + r"(?![\w-]|\.+[\w-])", "~", text)
    if user and len(user) >= 2:
        text = re.sub(r"(?<![\w-])" + re.escape(user) + r"(?![\w-])", "<user>", text,
                      flags=re.IGNORECASE if windows_home else 0)
    host = (host or "").rstrip(".")
    for name in dict.fromkeys((host, host.split(".")[0])):
        if len(name) >= 2:
            text = re.sub(r"(?<![\w-])" + re.escape(name) + r"(?![\w-])", "<host>", text, flags=re.IGNORECASE)
    return IPV4.sub("<ip>", text)


def redact_report(value, identity, schema=None):
    if schema is None:
        schema = {}
        if (isinstance(value, dict) and value.get("format") == "anyps5-report"
                and type(value.get("version")) is int and value["version"] == 1):
            path = Path(__file__).resolve().parents[1] / "docs/run-report.schema.json"
            with suppress(FileNotFoundError):
                schema = json.loads(path.read_text(encoding="utf-8"))
    if isinstance(value, str):
        return redact(value, **identity)
    if isinstance(value, list):
        return [redact_report(item, identity, schema.get("items", {})) for item in value]
    if isinstance(value, dict):
        properties = schema.get("properties", {})
        result = {}
        for key, item in value.items():
            redacted_key = key if key in properties else redact(key, **identity)
            if redacted_key in result:
                raise ValueError("duplicate JSON object keys after redaction")
            result[redacted_key] = redact_report(item, identity, properties.get(key, {}))
        return result
    return value


README = """AnyPS5 bug report

anyps5-report.json        the run report of the last run, redacted
anyps5.log                the log of the run (ANYPS5_LOG_FILE), redacted
anyps5-input.ini          the shared input mapping, redacted
anyps5-input-profile.ini  the title's input mapping overrides, redacted
anyps5-settings.ini       the display settings file, redacted
anyps5-settings.txt       the ANYPS5_ and APS5_ environment variables of the run, redacted
host.txt                  operating system, machine and Python version
README.txt                this file

Redacted: the home directory (as ~), the user and host names (as <user> and <host>),
IPv4 addresses (as <ip>), and controller serials in the settings and the connection
log (as <serial>). Nothing else is changed. Check the files before you attach the
bundle to a public report.
"""


def redact_setting(name, value, identity):
    if value and CONTROLLER_SERIAL_NAME.fullmatch(name):
        return "<serial>"
    return redact(value, **identity)


def settings_text(environ, identity):
    lines = [f"{name}={redact_setting(name, value, identity)}" for name, value in sorted(environ.items()) if name.startswith(("ANYPS5_", "APS5_"))]
    return "\n".join(lines) + ("\n" if lines else "No ANYPS5_ or APS5_ variables were set.\n")


def input_profile_path(report, input_config):
    game = report.get("game") if isinstance(report, dict) else None
    title_id = game.get("titleId") if isinstance(game, dict) else None
    if isinstance(title_id, str) and re.fullmatch(r"[A-Za-z0-9_-]{1,32}", title_id):
        config = Path(input_config)
        if config.name:
            return config.with_name(f"anyps5-input.{title_id}.ini")
    return None


def host_text():
    return (
        f"os: {platform.system()} {platform.release()}\n"
        f"machine: {platform.machine()}\n"
        f"processor: {platform.processor() or 'unknown'}\n"
        f"logical cpus: {os.cpu_count() or 'unknown'}\n"
        f"python: {platform.python_version()}\n"
    )


def text_encoding(content):
    if content.startswith((codecs.BOM_UTF32_LE, codecs.BOM_UTF32_BE)):
        return "utf-32"
    if content.startswith((codecs.BOM_UTF16_LE, codecs.BOM_UTF16_BE)):
        return "utf-16"
    return "utf-8-sig"


def read_text(path):
    content = Path(path).read_bytes()
    with TextIOWrapper(BytesIO(content), encoding=text_encoding(content), errors="replace") as stream:
        return stream.read()


def bundle_members(report, *, home, user, host, log=None, input_config=None, settings_file=None, environ=None):
    try:
        data = json.loads(Path(report).read_text(encoding="utf-8-sig"), object_pairs_hook=unique_json_object)
    except ValueError as error:
        raise ValueError(f"{report}: {error}") from error
    if not isinstance(data, dict):
        raise ValueError(f"{report}: run report must be a JSON object")
    identity = {"home": home, "user": user, "host": host}
    members = {"anyps5-report.json": json.dumps(redact_report(data, identity), indent=2, allow_nan=False) + "\n"}
    profile = input_profile_path(data, input_config) if input_config else None
    if profile is not None and profile.is_file():
        members["anyps5-input-profile.ini"] = redact(profile.read_text(encoding="utf-8", errors="replace"), **identity)
    if log is not None and Path(log).is_file():
        with Path(log).open("rb") as raw:
            encoding = text_encoding(raw.peek(4))
            source = raw
            if encoding != "utf-8-sig":
                content = raw.read()
                if APPEND_MARKER.search(content):
                    raise AmbiguousLogEncoding("log has ambiguous encoding; capture a fresh log using a single encoding")
                source = BytesIO(content)
            with TextIOWrapper(source, encoding=encoding, errors="replace") as stream:
                members["anyps5.log"] = redact(stream.read(), **identity)
    if input_config is not None and Path(input_config).is_file():
        members["anyps5-input.ini"] = redact(Path(input_config).read_text(encoding="utf-8", errors="replace"), **identity)
    if settings_file is not None and Path(settings_file).is_file():
        members["anyps5-settings.ini"] = redact(read_text(settings_file), **identity)
    if environ is not None:
        members["anyps5-settings.txt"] = settings_text(environ, identity)
    members["host.txt"] = redact(host_text(), **identity)
    members["README.txt"] = README
    return ((name, content.encode("utf-8", errors="backslashreplace")) for name, content in members.items())


def make_bundle(report, out, *, home, user, host, log=None, input_config=None, settings_file=None, environ=None):
    out = Path(out)
    if out.exists():
        raise FileExistsError(f"{out} already exists")
    members = bundle_members(report, home=home, user=user, host=host, log=log, input_config=input_config, settings_file=settings_file, environ=environ)
    names = []
    destination = out.open("xb")
    try:
        with destination, zipfile.ZipFile(destination, "w", compression=zipfile.ZIP_DEFLATED) as bundle:
            for name, content in members:
                bundle.writestr(name, content)
                names.append(name)
    except BaseException:
        with suppress(OSError):
            out.unlink()
        raise
    return sorted(names)


def identities():
    try:
        user = getpass.getuser()
    except Exception:
        user = ""
    return {"home": str(Path.home()), "user": user, "host": socket.gethostname()}


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="Bundle the run report, log and input mapping of an AnyPS5 run, with personal details redacted.")
    parser.add_argument("--report", default="anyps5-report.json", help="run report to include (default: anyps5-report.json)")
    parser.add_argument("--log", default=os.environ.get("ANYPS5_LOG_FILE") or None, help="log file to include (default: ANYPS5_LOG_FILE)")
    default_config = os.environ.get("ANYPS5_INPUT_CONFIG") or "anyps5-input.ini"
    parser.add_argument("--input-config", default=default_config, help="input mapping to include (default: ANYPS5_INPUT_CONFIG or ./anyps5-input.ini)")
    parser.add_argument("--settings-file", default="anyps5-settings.ini", help="display settings file to include (default: ./anyps5-settings.ini)")
    parser.add_argument("--out", default="bug-report.zip", help="bundle to write; an existing file is never overwritten (default: bug-report.zip)")
    parser.add_argument("--preview", action="store_true", help="list redacted ZIP entries and uncompressed sizes without writing an archive")
    args = parser.parse_args(argv)
    if not args.preview and not Path(args.report).is_file():
        print(f"bug_report: no run report at {args.report}", file=sys.stderr)
        return 1
    try:
        inputs = dict(log=args.log, input_config=args.input_config, settings_file=args.settings_file, environ=os.environ, **identities())
        if args.preview:
            sizes = sorted((name, len(content)) for name, content in bundle_members(args.report, **inputs))
            for name, size in sizes:
                write_stdout(f"{name} ({size} bytes)\n")
            return 0
        names = make_bundle(args.report, args.out, **inputs)
    except (OSError, ValueError, RecursionError) as error:
        message = str(error)
        if args.preview and not isinstance(error, AmbiguousLogEncoding):
            message = "could not prepare the preview. Check the run report and input files."
        print(f"bug_report: {message}", file=sys.stderr)
        return 1
    write_stdout(f"wrote {args.out}: {', '.join(names)}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
