import argparse
import errno
import html
import json
import os
import re
import stat
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

def stdout_is_regular_file_at(path):
    try:
        descriptor = os.fstat(sys.stdout.fileno())
    except (AttributeError, OSError, ValueError):
        return False
    if not stat.S_ISREG(descriptor.st_mode):
        return False
    try:
        target = os.stat(path)
    except FileNotFoundError:
        return False
    return os.path.samestat(descriptor, target)


FAILED_STATUSES = ("fail", "notrun")
SKIPPED_STATUSES = ("disabled",)
CTEST_SKIP = re.compile(r"SKIP_RETURN_CODE=\d+|SKIP_REGULAR_EXPRESSION_MATCHED", re.IGNORECASE)
SANITIZERS = ("address", "undefined", "thread")
NON_TIMESTAMP_PREFIX = (r"^(?!(?:(?!: runtime error: )[^\r\n])*?(?:(?<![\w./\\-])|(?<=\])-+)"
                        r"(?:\d{4}-\d{2}-\d{2}[T ])?\d{1,2}:\d{2}:\d{2}(?:[.:,]\d{1,9})?: runtime error: )")
REPORT_LINES = (
    re.compile(r"SUMMARY: \w+Sanitizer: .*"),
    re.compile(r"(?:ERROR|WARNING|FATAL): \w+Sanitizer: .*"),
    re.compile(NON_TIMESTAMP_PREFIX + r".*runtime error: .*", re.MULTILINE),
    re.compile(r"^\w+Sanitizer:DEADLYSIGNAL\b", re.MULTILINE),
)
SANITIZER_NAMES = r"(?:Address|Leak|Thread|UndefinedBehavior)Sanitizer"
FAILURE_LINES = (
    re.compile(rf"^(?:==\d+==[ \t]*)?SUMMARY: {SANITIZER_NAMES}: .+", re.MULTILINE),
    re.compile(rf"^(?:==\d+==[ \t]*)?(?:ERROR|WARNING|FATAL): {SANITIZER_NAMES}: .+", re.MULTILINE),
    re.compile(NON_TIMESTAMP_PREFIX + r".+:\d+:\d+: runtime error: .+", re.MULTILINE),
    re.compile(rf"^{SANITIZER_NAMES}:DEADLYSIGNAL\b", re.MULTILINE),
)
REPORT_LENGTH = 200


def results(path, *, root=None):
    if root is None:
        root = ET.parse(path).getroot()
    if root.tag not in ("testsuite", "testsuites"):
        raise ValueError(f"{path}: expected a JUnit testsuite or testsuites root, got {root.tag!r}")
    found = {}
    for case in root.iter("testcase"):
        name = case.get("name")
        if not name:
            raise ValueError(f"{path}: testcase has no name")
        if name in found:
            raise ValueError(f"{path}: testcase {name} is listed more than once")
        skipped, status = case.find("skipped"), case.get("status")
        if status is not None and status not in ("run", "fail", "notrun", "disabled", "None"):
            raise ValueError(f"{path}: invalid testcase status {status!r} for {name}")
        ctest_skip = skipped is not None and CTEST_SKIP.fullmatch(skipped.get("message", "").strip())
        if case.find("failure") is not None or case.find("error") is not None:
            outcome = "failed"
        elif status == "notrun" and not ctest_skip:
            outcome = "notrun"
        elif status in SKIPPED_STATUSES:
            outcome = "skipped"
        elif status in FAILED_STATUSES and not ctest_skip:
            outcome = "failed"
        elif (skipped is None or ctest_skip) and first_report(case_output(case), FAILURE_LINES):
            outcome = "failed"
        elif skipped is not None:
            outcome = "skipped"
        else:
            outcome = "passed"
        found[name] = outcome
    if not found:
        raise ValueError(f"{path}: the report lists no tests")
    return found


def case_output(case):
    return (case.findtext("system-out") or "") + "\n" + (case.findtext("system-err") or "")


def report_excerpt(text):
    line = " ".join(text.split())
    return line if len(line) <= REPORT_LENGTH else line[:REPORT_LENGTH - 3] + "..."


def first_report(output, patterns=REPORT_LINES):
    if ((patterns is REPORT_LINES or patterns is FAILURE_LINES) and
            "Sanitizer:" not in output and "runtime error: " not in output):
        return ""
    for pattern in patterns:
        if match := pattern.search(output):
            return report_excerpt(match.group(0))
    return ""


def ctest_failure_reasons(root):
    reasons = {}
    for case in root.iter("testcase"):
        for element in case:
            if element.tag in ("failure", "error") and (message := report_excerpt(element.get("message", ""))):
                reasons.setdefault(case.get("name"), message)
    return reasons


def reports(path, *, root=None):
    if root is None:
        root = ET.parse(path).getroot()
    found = {}
    for case in root.iter("testcase"):
        output = [case_output(case)]
        for element in case:
            if element.tag in ("failure", "error"):
                output.extend((element.text or "", element.get("message", "")))
        text = "\n".join(output)
        if report := first_report(text, FAILURE_LINES) or first_report(text):
            found[case.get("name")] = report
    return found


def load_known(path, sanitizers):
    known, seen = {}, set()
    try:
        text = path.read_text(encoding="utf-8-sig")
    except UnicodeDecodeError as error:
        raise ValueError(f"{path}: {error}") from error
    for number, line in enumerate(text.splitlines(), 1):
        if not line.strip():
            continue
        location = f"{path}:{number}"
        fields = line.split(None, 2)
        if len(fields) < 3:
            raise ValueError(f"{location}: expected a test name, its sanitizers and a reason")
        test, names, reason = fields[0], fields[1].split(","), fields[2].strip()
        if any(name not in SANITIZERS for name in names):
            raise ValueError(f"{location}: sanitizers must be a comma-separated list of {', '.join(SANITIZERS)}")
        for name in names:
            if (test, name) in seen:
                raise ValueError(f"{location}: {test} is already listed for {name}")
            seen.add((test, name))
        if set(names) & set(sanitizers):
            known[test] = f"{known[test]}; {reason}" if test in known else reason
    return known


def cell(text):
    return " ".join(text.split()).replace("|", "\\|")


def detail_cell(text):
    literal = html.escape(" ".join(text.split()), quote=False)
    literal = re.sub(r"\\+(?=\|)", lambda match: "&#92;" * len(match[0]), literal)
    return literal.replace("|", "\\|")


def test_name(text):
    if not any(character in text for character in "|`\r\n"):
        return f"`{text}`"
    text = text.replace("\r", r"\r").replace("\n", r"\n")
    return "<code>" + "".join(character if character.isalnum() or character == " " else f"&#{ord(character)};"
                            for character in text) + "</code>"


def summarize(title, found, known=None, details=None, *, ctest_reasons=None):
    known, details, ctest_reasons = known or {}, details or {}, ctest_reasons or {}
    counts = {outcome: sum(1 for value in found.values() if value == outcome) for outcome in ("passed", "skipped")}
    failed = sorted(name for name, outcome in found.items() if unexpected_failure(name, outcome, known))
    expected = sorted(name for name, outcome in found.items() if outcome == "failed" and name in known)
    tally = f"{len(failed) + len(expected)} failed" + (f" ({len(expected)} known)" if expected else "")
    lines = [f"### {title}", "",
             f"{len(found)} tests: {counts['passed']} passed, {counts['skipped']} skipped, {tally}.", ""]
    has_ctest_reasons = any(name in ctest_reasons and name not in details for name in failed)
    if has_ctest_reasons or any(name in details for name in failed):
        heading = "First sanitizer report or CTest failure" if has_ctest_reasons else "First sanitizer report"
        lines += [f"| Failed test | {heading} |", "| - | - |"]
        lines += [f"| {test_name(name)} | {detail_cell(details.get(name, ctest_reasons.get(name, '')))} |"
                  for name in failed] + [""]
    elif failed:
        lines += ["| Failed test |", "| - |"] + [f"| {test_name(name)} |" for name in failed] + [""]
    if expected:
        lines += ["| Known failure | Reason |", "| - | - |"] + [f"| {test_name(name)} | {detail_cell(known[name])} |" for name in expected] + [""]
    recovered = sorted(name for name in known if found.get(name) == "passed")
    if recovered:
        lines += ["| Listed as known but passed | Reason |", "| - | - |"] + [f"| {test_name(name)} | {detail_cell(known[name])} |" for name in recovered] + [""]
    absent = sorted(name for name in known if name not in found)
    if absent:
        lines += ["| Listed as known but not in this run |", "| - |"] + [f"| {test_name(name)} |" for name in absent] + [""]
    return "\n".join(lines) + "\n", bool(failed)


def unexpected_failure(name, outcome, known):
    return outcome == "notrun" or (outcome == "failed" and name not in known)


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="summarize a sanitizer test run and fail when a test failed")
    parser.add_argument("junit", type=Path, help="the file written by ctest --output-junit")
    parser.add_argument("--title", default="Sanitizer run", help="heading of the summary")
    parser.add_argument("--summary", type=Path, help="also append the summary to this file, such as $GITHUB_STEP_SUMMARY")
    parser.add_argument("--known", type=Path,
                        help="known failures, one per line: test name, comma-separated sanitizers and the reason")
    parser.add_argument("--sanitizer", action="append", choices=SANITIZERS, default=[],
                        help="sanitizer the build used; repeat for several. Selects the --known entries that apply")
    parser.add_argument("--json", action="store_true", help="write structured triage to stdout; --summary still appends Markdown")
    args = parser.parse_args(argv)
    if args.known and not args.sanitizer:
        parser.error("--known needs at least one --sanitizer")
    if args.sanitizer and not args.known:
        parser.error("--sanitizer needs --known")
    try:
        if args.summary:
            for source in (args.junit, args.known):
                if source is not None and (source.resolve() == args.summary.resolve() or
                                           (source.exists() and args.summary.exists() and source.samefile(args.summary))):
                    raise ValueError(f"summary output must differ from input: {source}")
        known = load_known(args.known, args.sanitizer) if args.known else {}
        root = ET.parse(args.junit).getroot()
        found, details = results(args.junit, root=root), reports(args.junit, root=root)
        text, failing = summarize(args.title, found, known, details, ctest_reasons=ctest_failure_reasons(root))
        output = text
        if args.json:
            output = json.dumps({"title": args.title, "unexpected_failure": failing,
                                 "tests": [{"name": name, "outcome": "failed" if found[name] == "notrun" else found[name],
                                            "known_reason": known.get(name), "report": details.get(name),
                                            "unexpected": unexpected_failure(name, found[name], known)}
                                           for name in sorted(found)],
                                 "known_not_run": sorted(set(known) - set(found))}, ensure_ascii=False, indent=2) + "\n"
        if args.json and args.summary and stdout_is_regular_file_at(args.summary):
            raise ValueError(f"summary output must not be the same file as stdout: {args.summary}")
        if args.summary:
            with args.summary.open("a", encoding="utf-8") as summary:
                summary.write(text)
    except ET.ParseError as error:
        print(f"sanitizer_report: {args.junit}: {error}", file=sys.stderr)
        return 2
    except (OSError, ValueError, RuntimeError) as error:
        print(f"sanitizer_report: {error}", file=sys.stderr)
        return 2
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
    return 1 if failing else 0


if __name__ == "__main__":
    sys.exit(main())
