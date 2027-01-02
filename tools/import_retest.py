"""Compare saved import tracker rows with the local HEAD and optional gh pr list JSON."""

import argparse
import errno
import gzip
import io
import json
import os
import re
import subprocess
import sys
import zlib
from collections import Counter
from pathlib import Path

import pr_overlap
from performance_compare import unique_json_object


def read_input(path):
    with path.open("rb") as stream:
        compressed = stream.peek(2)[:2] == b"\x1f\x8b"
        source = gzip.GzipFile(fileobj=stream) if compressed else stream
        data = source.read(4194305)
    if len(data) > 4194304:
        raise ValueError(f"{path}: input exceeds 4 MiB")
    try:
        return data.decode("utf-8-sig")
    except UnicodeDecodeError as error:
        raise ValueError(f"{path}: {error}") from error


def without_html_comments(text):
    visible = []
    position = 0
    while True:
        start = text.find("<!--", position)
        if start == -1:
            visible.append(text[position:])
            return "".join(visible)
        end = text.find("-->", start + 4)
        if end == -1:
            line = text.count("\n", 0, start) + 1
            raise ValueError(f"unterminated HTML comment at line {line}")
        visible.append(text[position:start])
        comment = text[start:end + 3]
        visible.append(" " + "\n" * comment.count("\n") + " ")
        position = end + 3


def tracker_rows(text):
    rows = {}
    for line, raw in enumerate(without_html_comments(text).splitlines(), 1):
        row = raw.strip()
        cells = []
        separators = []
        start = 0
        backslashes = 0
        for index, character in enumerate(row):
            if character == "\\":
                backslashes += 1
                continue
            if character == "|" and backslashes % 2 == 0:
                cells.append(row[start:index])
                separators.append(index)
                start = index + 1
            backslashes = 0
        cells.append(row[start:])
        if separators and separators[0] == 0:
            cells.pop(0)
        if separators and separators[-1] == len(row) - 1:
            cells.pop()
        cells = [cell.strip() for cell in cells]
        if len(cells) >= 3 and not cells[0] and cells[2] in ("Function", "Data"):
            raise ValueError(f"invalid import row at line {line}")
        if len(cells) < 2 or cells[1] not in ("Function", "Data"):
            continue
        name = cells[0].removeprefix("`").removesuffix("`")
        if len(cells) != 3 or not re.fullmatch(r"[A-Za-z_$][A-Za-z0-9_.$]{0,511}", name):
            raise ValueError(f"invalid import row at line {line}")
        numbers = sorted({int(n) for n in re.findall(
            r"(?:^|[\s(<])https://(?:www\.)?github\.com/boykopovar/AnyPS5/pull/([1-9][0-9]{0,8})"
            r"(?=$|[\s)>/?#]|[.,;](?:\s|$))", cells[2], re.I)})
        if name in rows or len(rows) >= 2048 or len(numbers) > 64:
            raise ValueError(f"duplicate import or tracker limit at line {line}")
        rows[name] = dict(line=line, kind=cells[1], links=numbers)
    if not rows:
        raise ValueError("expected | `symbol` | Function or Data | PR links | rows")
    return rows


def pull_snapshot(items):
    if not isinstance(items, list):
        raise ValueError("expected gh pr list JSON array")
    result = {}
    for item in items:
        if not isinstance(item, dict):
            raise ValueError("invalid PR record")
        number, state, mergeable, body = (item.get(k) for k in ("number", "state", "mergeable", "body"))
        if (type(number) is not int or number <= 0 or number in result
                or state not in ("OPEN", "CLOSED", "MERGED")
                or mergeable not in ("MERGEABLE", "CONFLICTING", "UNKNOWN")
                or not isinstance(body, str) or len(body) > 65536):
            raise ValueError("invalid or duplicate PR metadata")
        result[number] = dict(state=state, mergeable=mergeable,
                              depends=sorted(pr_overlap.depends_on(body)))
    return result


def import_retest(rows, pulls, revision, observed):
    names = [name for name, row in rows.items() if row["kind"] == "Function"]
    status = pr_overlap.main_status(names, revision) if names else {}
    imports = []
    for name, row in rows.items():
        libraries = status.get(pr_overlap.canonical(name), {})
        if row["kind"] == "Data":
            classification = "manual-data"
        elif not libraries:
            classification = "no-match"
        elif len(libraries) > 1:
            classification = "ambiguous"
        else:
            classification = next(iter(libraries.values()))
        imports.append(dict(symbol=name, source=classification, libraries=libraries, **row))
    linked = sorted({number for row in imports for number in row["links"]})
    prerequisite_numbers = sorted({dependency for number in linked
                                   for dependency in pulls.get(number, {}).get("depends", [])})
    prerequisites = {}
    for number in prerequisite_numbers:
        pull = pulls.get(number, dict(state="unknown"))
        prerequisites[number] = dict(state=pull["state"])
        if pull["state"] == "OPEN":
            prerequisites[number]["mergeable"] = pull["mergeable"]
    by_pull = {}
    for row in imports:
        for number in row["links"]:
            by_pull.setdefault(number, {"Function": [], "Data": []})[row["kind"]].append(row["symbol"])
    for kinds in by_pull.values():
        for symbols in kinds.values():
            symbols.sort()
    return dict(version=1, revision=revision, observed=observed,
                revision_differs=observed != revision if observed else None,
                counts=dict(Counter(row["source"] for row in imports)), imports=imports,
                pulls={n: pulls.get(n, dict(state="unknown")) for n in linked},
                prerequisites=prerequisites,
                by_pull=by_pull,
                unlinked=sum(not row["links"] for row in imports),
                limitations="Source estimates only. A stub can be a conditional gap. Review linked patches and data manually. "
                            "Missing links do not exclude ongoing work. Rerun startup to verify.")


def pull_state_label(pull):
    label = pull["state"]
    if label == "OPEN":
        label += " " + pull["mergeable"]
    return label


def markdown(report, by_pr=False):
    yield f"Observed `{report['observed'] or 'unknown'}` / inspected `{report['revision']}`"
    yield report["limitations"]
    yield ", ".join(f"{key} {value}" for key, value in sorted(report["counts"].items()))
    yield "\n| Symbol | Line | Source | Linked candidates |"
    yield "|---|---|---|---|"
    for row in report["imports"]:
        links = []
        for n in row["links"]:
            pr = report["pulls"][n]
            dep = ", ".join(f"#{d} {pull_state_label(report['prerequisites'][d])}"
                             for d in pr.get("depends", []))
            label = pull_state_label(pr)
            links.append(f"#{n} {label}" + (f" depends on {dep}" if dep else ""))
        yield f"| `{row['symbol']}` | {row['line']} | {row['source']} | {', '.join(links) or 'unlinked'} |"
    if by_pr:
        yield "\n| Pull request | Functions | Data |"
        yield "|---|---|---|"
        for number, kinds in sorted(report["by_pull"].items()):
            functions = ", ".join(f"`{symbol}`" for symbol in kinds["Function"]) or "—"
            data = ", ".join(f"`{symbol}`" for symbol in kinds["Data"]) or "—"
            yield f"| #{number} | {functions} | {data} |"
        yield f"\nUnlinked imports: {report['unlinked']}"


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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tracker", type=Path, help="Markdown table with symbol, Function/Data and PR links")
    parser.add_argument("--prs", type=Path, help="saved gh pr list --state all --json number,state,mergeable,body")
    parser.add_argument("--observed", help="full commit ID of the startup capture")
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--by-pr", action="store_true", help="include an import summary grouped by linked PR")
    args = parser.parse_args()
    if args.observed and not re.fullmatch("[a-f0-9]{40}", args.observed):
        parser.error("expected a full lowercase commit ID")
    try:
        rows = tracker_rows(read_input(args.tracker))
        pulls = pull_snapshot(json.loads(read_input(args.prs), object_pairs_hook=unique_json_object)) if args.prs else {}
        revision = pr_overlap.git("rev-parse", "HEAD").strip()
        result = import_retest(rows, pulls, revision, args.observed)
        write_stdout((json.dumps(result, indent=2) if args.json else "\n".join(markdown(result, args.by_pr))) + "\n")
    except (OSError, zlib.error, EOFError, ValueError, RecursionError, RuntimeError, subprocess.SubprocessError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
