import argparse
import bisect
import errno
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, replace
from functools import cache
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import base_ref
from check_conventions import DEBT, DEBT_CHANGES, DEBT_DIR, DEBT_TARGET, debt_entries, is_debt_fragment

ROOT = Path(__file__).resolve().parent.parent
OPERATION = re.compile(r"## (add|change|remove) (.+)")
ROW = re.compile(r"\| (?!-)(?!Name \|).*\|")
LIBRARY = re.compile(r"[A-Za-z0-9._-]+")


class FoldError(Exception):
    pass


class HistoryError(Exception):
    pass


def debt_file(library):
    if not isinstance(library, str) or not LIBRARY.fullmatch(library) or library.startswith(".") or library.endswith(".") or ".." in library:
        raise FoldError(f"invalid library name: {library!r}")
    return DEBT if library == Path(DEBT).stem else f"{DEBT_DIR}{library}.md"


@dataclass
class Operation:
    fragment: str
    line: int
    library: str
    kind: str
    target: str
    body: str


class Line(str):
    def __new__(cls, text, origin):
        line = super().__new__(cls, text)
        line.origin = origin
        return line


def _parse_file(path, name, exists):
    try:
        text = path.read_text(encoding="utf-8-sig")
    except (OSError, UnicodeError) as error:
        raise FoldError(f"{path}: {error}") from error
    return _parse_text(text, name, exists)


def parse_fragment(blobs, name):
    try:
        text = blobs[name].decode("utf-8-sig")
    except UnicodeError as error:
        raise FoldError(f"{name}: {error}") from error
    return _parse_text(text.replace("\r\n", "\n").replace("\r", "\n"), name, blobs.__contains__)


def _parse_text(text, name, exists):
    operations, library, current, body_lines = [], None, None, None
    for number, line in enumerate(text.split("\n"), 1):
        if line.startswith("# "):
            library, current, body_lines = line[2:].strip(), None, None
            try:
                target_file = debt_file(library)
            except FoldError as error:
                raise FoldError(f"{name}:{number}: {error}") from error
            if not exists(target_file):
                raise FoldError(f"{name}:{number}: no debt file for {library}")
        elif match := OPERATION.fullmatch(line.strip()):
            if library is None:
                raise FoldError(f"{name}:{number}: operation before a '# <library>' line")
            body_lines = []
            current = Operation(name, number, library, match[1], match[2].strip(), body_lines)
            operations.append(current)
        elif line.startswith("#"):
            raise FoldError(f"{name}:{number}: expected '# <library>' or '## add|change|remove ...'")
        elif current is not None:
            body_lines.append(line)
        elif line.strip():
            raise FoldError(f"{name}:{number}: text outside an operation")
    for operation in operations:
        raw_lines = operation.body
        leading = next((index for index, line in enumerate(raw_lines) if line.strip()), len(raw_lines))
        body = "\n".join(raw_lines).strip("\n")
        operation.body = body
        body_spans = _spans_from_lines(body.split("\n")) if body else []
        count = len(body_spans)
        expected = {"add": count >= 1, "change": count == 1, "remove": count == 0}[operation.kind]
        if not expected or (count and not body.startswith(("- ", "| "))):
            raise FoldError(f"{name}:{operation.line}: '{operation.kind}' takes {'one or more entries' if operation.kind == 'add' else 'one entry' if operation.kind == 'change' else 'no entry'}")
        covered = {index for begin, end, _ in body_spans for index in range(begin, end)}
        for index, line in enumerate(body.split("\n")):
            if line.strip() and index not in covered:
                raise FoldError(f"{name}:{operation.line + 1 + leading + index}: unconsumed text in '{operation.kind}' body")
    return operations


def parse(path, root):
    return _parse_file(path, path.relative_to(root).as_posix(), lambda name: (root / name).is_file())


def _spans_from_lines(lines):
    found = []
    start = None
    entry_lines = None
    blanks = []
    for index, line in enumerate(lines):
        if line.startswith("- "):
            if start is not None:
                found.append((start, start + len(entry_lines), "\n".join(entry_lines)))
            start = index
            entry_lines = [line]
            blanks = []
        elif start is not None and line.startswith((" ", "\t")):
            entry_lines += blanks + [line]
            blanks = []
        elif line.strip():
            if start is not None:
                found.append((start, start + len(entry_lines), "\n".join(entry_lines)))
                start = None
                entry_lines = None
            if line.startswith("| ") and ROW.fullmatch(line):
                found.append((index, index + 1, line))
        else:
            blanks.append(line)
    if start is not None:
        found.append((start, start + len(entry_lines), "\n".join(entry_lines)))
    return found


def units(text):
    return {begin + 1: entry for begin, _, entry in _spans_from_lines(text.split("\n"))}


def spans(text):
    lines = text.split("\n")
    return _spans_from_lines(lines), lines


def _find_index(found, operation):
    needle = operation.target
    match_index = -1
    count = 0
    for index, (_, _, entry) in enumerate(found):
        if needle in entry:
            match_index = index
            count += 1
    if count != 1:
        raise FoldError(f"{operation.fragment}:{operation.line}: '{operation.target}' matches {count} entries of {operation.library}, not one")
    return match_index


def find(found, operation):
    begin, end, _ = found[_find_index(found, operation)]
    return begin, end


def target(entry):
    first = entry.partition("\n")[0]
    if "](" not in first:
        return None
    match = DEBT_TARGET.search(first)
    return match[1] if match else None


def spaced(found):
    prev_end = None
    for begin, end, entry in found:
        if entry.startswith("- "):
            if prev_end is not None and begin == prev_end:
                return False
            prev_end = end
    return True


def space(lines):
    result = []
    for line in lines:
        if line.startswith("- ") and result and result[-1].strip():
            result.append("")
        result.append(line)
    return result


def _has_following_continuation(lines, index):
    while index < len(lines):
        line = lines[index]
        if line.startswith((" ", "\t")):
            return True
        if line.strip():
            return False
        index += 1
    return False


def _apply_state(lines, found, operation):
    if operation.kind == "add":
        row = operation.body.startswith("| ")
        gap = not row and spaced(found)
        heading = f"### {operation.target}"
        try:
            start = lines.index(heading)
        except ValueError:
            if lines and lines[-1].strip():
                lines.append("")
            start = len(lines)
            lines.append(heading)
            lines.append("")
        stop = next((index for index in range(start + 1, len(lines)) if lines[index].startswith("#")), len(lines))
        inside = [span for span in found if start < span[0] < stop and span[2].startswith("| ") == row]
        op_target = target(operation.body) if inside else None
        same = [span for span in inside if op_target in span[2] and target(span[2]) == op_target] if op_target else []
        at = (same or inside)[-1][1] if inside else start + 1
        body_lines = operation.body.split("\n")
        new = space(body_lines) if gap else body_lines
        if not inside or gap:
            new = [""] + new
        lines[at:at] = new
        delta = len(new)
        if _has_following_continuation(lines, at + delta):
            return lines, _spans_from_lines(lines)
        inserted = [(at + begin, at + end, entry) for begin, end, entry in _spans_from_lines(new)]
        insert_pos = bisect.bisect_left(found, (at, -1, ""))
        if insert_pos < len(found):
            for index in range(insert_pos, len(found)):
                begin, end, entry = found[index]
                found[index] = (begin + delta, end + delta, entry)
        found[insert_pos:insert_pos] = inserted
        return lines, found
    index = _find_index(found, operation)
    begin, end, _ = found[index]
    if operation.kind == "change":
        replacement = operation.body.split("\n")
        lines[begin:end] = replacement
        new_end = begin + len(replacement)
        delta = new_end - end
        if _has_following_continuation(lines, new_end):
            return lines, _spans_from_lines(lines)
        updated = [(begin + b, begin + e, entry) for b, e, entry in _spans_from_lines(replacement)]
        if delta:
            for pos in range(index + 1, len(found)):
                b, e, entry = found[pos]
                found[pos] = (b + delta, e + delta, entry)
        found[index:index + 1] = updated
        return lines, found
    if end < len(lines) and not lines[end].strip() and (begin == 0 or not lines[begin - 1].strip()):
        end += 1
    del lines[begin:end]
    delta = begin - end
    if _has_following_continuation(lines, begin):
        return lines, _spans_from_lines(lines)
    del found[index]
    for pos in range(index, len(found)):
        b, e, entry = found[pos]
        found[pos] = (b + delta, e + delta, entry)
    return lines, found


def apply(text, operation):
    found, lines = spans(text)
    lines, _ = _apply_state(lines, found, operation)
    return "\n".join(lines)


def read_debt(path, name):
    return bytes_to_text(path.read_bytes(), name)


def bytes_to_text(raw, name):
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError as error:
        prefix = raw[:error.start].replace(b"\r\n", b"\n").replace(b"\r", b"\n")
        line = prefix.count(b"\n") + 1
        raise FoldError(f"{name}:{line}: {error}") from error
    return text.replace("\r\n", "\n").replace("\r", "\n")


def _locate_added(lines, found, operation, first):
    added = [(line, first + number - 1) for number, entry in units(operation.body).items() for line in [entry.partition("\n")[0]]]
    for begin, _, _ in found:
        if not isinstance(lines[begin], Line):
            index = next(index for index, (line, _) in enumerate(added) if line == lines[begin])
            line, number = added.pop(index)
            lines[begin] = Line(line, (operation.fragment, number))


def _fold_lines(operations, read, first_line=None):
    states, claimed, problems = {}, {}, []
    for operation in operations:
        if operation.library not in states:
            try:
                text = read(debt_file(operation.library))
            except FoldError as error:
                problems.append(str(error))
                states[operation.library] = None
                continue
            found, lines = spans(text)
            if first_line is not None:
                lines = [Line(line, (debt_file(operation.library), number)) for number, line in enumerate(lines, 1)]
            states[operation.library] = [lines, found]
        if states[operation.library] is None:
            continue
        if operation.kind != "add":
            try:
                key = (operation.library, find(states[operation.library][1], operation))
            except FoldError as error:
                problems.append(str(error))
                continue
            previous = claimed.get(key)
            if previous is not None and previous.fragment == operation.fragment:
                problems.append(f"{previous.fragment}:{previous.line} and {operation.fragment}:{operation.line} both target the same {operation.library} entry; name each entry once per fragment")
            elif previous is not None:
                problems.append(f"{operation.fragment}:{operation.line} and {previous.fragment}:{previous.line} both target the same {operation.library} entry; merge them into one fragment")
            claimed[key] = operation
    if problems:
        raise FoldError("\n".join(problems))
    for operation in operations:
        lines, found = states[operation.library]
        states[operation.library] = lines, found = list(_apply_state(lines, found, operation))
        if first_line is not None and operation.kind != "remove":
            _locate_added(lines, found, operation, first_line(operation))
    return {library: lines for library, (lines, _) in states.items()}


def _fold_operations(operations, read):
    return {library: "\n".join(lines) for library, lines in _fold_lines(operations, read).items()}


def fold_blobs(blobs):
    fragments = sorted((name for name in blobs if is_debt_fragment(name)), key=Path)
    operations = [operation for name in fragments for operation in parse_fragment(blobs, name)]
    return _fold_operations(operations, lambda name: bytes_to_text(blobs[name], name))


def _pending(root):
    @cache
    def exists(name):
        return os.path.isfile(os.path.join(root, name))

    fragments = sorted((root / DEBT_CHANGES).glob("*.md"))
    return fragments, [operation for path in fragments for operation in _parse_file(path, f"{DEBT_CHANGES}{path.name}", exists)]


def fold(root, write):
    fragments, operations = _pending(root)
    texts = _fold_operations(operations, lambda name: read_debt(root / name, name))
    if write:
        for library, text in texts.items():
            with (root / debt_file(library)).open("w", encoding="utf-8", newline="\n") as output:
                output.write(text)
        for path in fragments:
            path.unlink()
    return texts, fragments


def fold_origins(root):
    fragments, operations = _pending(root)
    sources = {f"{DEBT_CHANGES}{path.name}": path.read_text(encoding="utf-8-sig") for path in fragments}

    def first_line(operation):
        _, end = _operation_lines(sources[operation.fragment], operation)
        return end - operation.body.count("\n")

    folded = _fold_lines(operations, lambda name: read_debt(root / name, name), first_line)
    texts = {library: "\n".join(lines) for library, lines in folded.items()}
    origins = {library: {number: line.origin for number, line in enumerate(lines, 1) if isinstance(line, Line)} for library, lines in folded.items()}
    return texts, origins


def _git(root, *args, data=None):
    try:
        return subprocess.run(["git", "-C", str(root), "-c", "core.quotePath=false", *args], input=data, capture_output=True, check=True).stdout
    except subprocess.CalledProcessError as error:
        detail = error.stderr.decode("utf-8", errors="replace").strip().split("\n")[0]
        raise HistoryError(f"git {args[0]} failed: {detail or f'exit status {error.returncode}'}") from error
    except OSError as error:
        raise HistoryError(f"git: {error.strerror or error}") from error


def _words(root, *args):
    return _git(root, *args).decode("utf-8", errors="replace").split()


def _merged(root, base, head):
    if _words(root, "merge-base", base, head) == [base]:
        return head
    try:
        tree = _words(root, "merge-tree", "--write-tree", base, head)[0]
    except HistoryError as error:
        raise HistoryError("the branch does not merge cleanly into its base") from error
    identity = ["-c", "user.name=debt_fold", "-c", "user.email=debt_fold@invalid"]
    return _git(root, *identity, "commit-tree", tree, "-p", base, "-p", head, "-m", "merge").decode().strip()


def _blobs(root, revision):
    listed = _git(root, "ls-tree", "-rz", "--full-tree", revision, "--", DEBT, DEBT_DIR).decode("utf-8", errors="replace").split("\0")
    objects = {path: fields.split()[2] for fields, path in (entry.split("\t", 1) for entry in listed if entry) if path.endswith(".md")}
    data = _git(root, "cat-file", "--batch", data="".join(f"{name}\n" for name in objects.values()).encode())
    texts, offset = {}, 0
    for path in objects:
        end = data.index(b"\n", offset)
        name, *header = data[offset:end].decode("ascii", errors="replace").split()
        if len(header) != 2:
            raise HistoryError(f"git cat-file: no object {name}")
        size = int(header[1])
        texts[path] = data[end + 1:end + 1 + size].decode("utf-8-sig", errors="replace").replace("\r\n", "\n")
        offset = end + 2 + size
    return texts


def _histories(root, revision, paths):
    histories, commit = {}, None
    wanted = [DEBT_CHANGES] if len(paths) > 100 else sorted(paths)
    for item in _git(root, "log", "-z", "-c", "--format=@%H", "--name-only", revision, "--", *wanted).decode("utf-8", errors="replace").split("\0"):
        item = item.lstrip("\n")
        if item.startswith("@"):
            commit = item[1:]
        elif item:
            histories.setdefault(item, []).append(commit)
    return histories


def _line_commits(root, revision, path, ranges):
    limits = [f"-L{begin + 1},{end}" for begin, end in sorted(ranges)]
    text = _git(root, "blame", "--porcelain", *limits, revision, "--", path).decode("utf-8", errors="replace")
    return {int(number): commit for commit, number in re.findall(r"^([0-9a-f]{40,}) \d+ (\d+)", text, re.M)}


def _operation_lines(text, operation):
    lines, end = text.split("\n"), operation.line
    if operation.body.strip():
        while not lines[end].strip():
            end += 1
        end += operation.body.count("\n") + 1
    return operation.line - 1, end


def _ancestry(root, revision, commits):
    bits = {commit: 1 << index for index, commit in enumerate(sorted(commits))}
    reached = {}
    for line in _git(root, "rev-list", "--topo-order", "--reverse", "--parents", revision).decode().split("\n"):
        if line:
            commit, *parents = line.split()
            seen = bits.get(commit, 0)
            for parent in parents:
                seen |= reached.get(parent, 0)
            reached[commit] = seen
    return lambda ancestor, commit: bool(reached[commit] & bits[ancestor])


def _at_head(root, head, findings):
    texts = _blobs(root, head)
    lines = {}
    for path in {operation.fragment for operation, *_ in findings} & texts.keys():
        try:
            for operation in _parse_text(texts[path], path, texts.__contains__):
                lines[path, operation.library, operation.kind, operation.target] = operation.line
        except FoldError:
            continue
    return [(replace(operation, line=lines.get((operation.fragment, operation.library, operation.kind, operation.target), operation.line)), *rest)
            for operation, *rest in findings]


def stale_detail(operation, file, fragment, commit):
    effect = "deletes the newer text" if operation.kind == "remove" else "restores the older text"
    return f"the entry in {file} changed in {commit[:12]}, after this fragment ({fragment[:12]}); folding {effect}"


def stale(root, base=None, head="HEAD"):
    shallow, head, *bases = _words(root, "rev-parse", "--is-shallow-repository", f"{head}^0", *([f"{base}^0"] if base is not None else []))
    if shallow != "false":
        raise HistoryError("the clone is shallow")
    own, touched, revision = set(), None, head
    if base is not None:
        base = bases[0]
        if not _git(root, "diff", "--name-only", f"{base}...{head}", "--", DEBT, DEBT_DIR):
            return []
        revision = _merged(root, base, head)
        own = set(_words(root, "rev-list", f"{base}..{head}"))
        touched = set(_git(root, "diff", "--name-only", "-z", base, revision, "--", DEBT, DEBT_DIR).decode("utf-8", errors="replace").split("\0"))
    texts = _blobs(root, revision)
    ranges, targets = {}, []
    found = {}
    for path in sorted(texts):
        if not path.startswith(DEBT_CHANGES):
            continue
        try:
            operations = _parse_text(texts[path], path, texts.__contains__)
        except FoldError:
            continue
        for operation in operations:
            file = debt_file(operation.library)
            if operation.kind == "add" or file not in texts or touched is not None and path not in touched and file not in touched:
                continue
            if file not in found:
                found[file] = spans(texts[file])[0]
            try:
                span = find(found[file], operation)
            except FoldError:
                continue
            ranges.setdefault(file, set()).add(span)
            targets.append((operation, file, span))
    if not targets:
        return []
    histories = _histories(root, revision, {operation.fragment for operation, _, _ in targets})
    targets = [target for target in targets if target[0].fragment in histories]

    def blame(ranges):
        with ThreadPoolExecutor(8) as executor:
            return dict(zip(ranges, executor.map(lambda path: _line_commits(root, revision, path, ranges[path]), ranges)))

    def commits_of(lines, path, span):
        return {lines[path][number] for number in range(span[0] + 1, span[1] + 1)}

    lines = blame(ranges)
    changes = [(operation, file, commits_of(lines, file, span)) for operation, file, span in targets]
    before = _ancestry(root, revision, set().union(*(commits for _, _, commits in changes)))
    if touched is None:
        changes = [change for change in changes if not all(before(commit, histories[change[0].fragment][-1]) for commit in change[2])]
    ranges = {}
    for operation, _, _ in changes:
        ranges.setdefault(operation.fragment, set()).add(_operation_lines(texts[operation.fragment], operation))
    lines = blame(ranges)
    findings = []
    for operation, file, commits in changes:
        written = commits_of(lines, operation.fragment, _operation_lines(texts[operation.fragment], operation))
        if written & own:
            commits = commits - own
        elif touched is not None:
            commits = commits & own
        newest = next((commit for commit in histories[operation.fragment] if commit in written), min(written))
        findings += [(operation, file, newest, commit) for commit in sorted(commits) if not any(before(commit, line) for line in written)]
    return _at_head(root, head, findings) if base is not None and findings else findings


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="apply the debt fragments in docs/dev/debt/changes/ to the debt files")
    parser.add_argument("--check", action="store_true", help="check that every fragment applies, change nothing")
    parser.add_argument("--show", metavar="LIBRARY", help="print LIBRARY's debt file with the pending fragments applied")
    parser.add_argument("--stale", action="store_true", help="like --check, but look for fragments older than the entry they replace in all fragments, not only those the branch concerns")
    parser.add_argument("--base", help="branch the pull request targets (default: upstream/main, then origin/main, then main)")
    parser.add_argument("--root", type=Path, default=ROOT)
    args = parser.parse_args(argv)
    try:
        root_is_directory = args.root.is_dir()
    except OSError as error:
        parser.error(f"{args.root}: {error.strerror or error}")
    if not root_is_directory:
        parser.error(f"{args.root}: root must be an existing directory")
    try:
        target = debt_file(args.show) if args.show is not None else None
        texts, fragments = fold(args.root, write=not (args.check or args.stale or args.show is not None))
    except FoldError as error:
        print(error, file=sys.stderr)
        return 1
    if target is not None:
        path = args.root / target
        if not path.is_file():
            print(f"no debt file for {args.show}", file=sys.stderr)
            return 1
        text = texts.get(args.show)
        if text is None:
            try:
                text = read_debt(path, target)
            except FoldError as error:
                print(error, file=sys.stderr)
                return 1
        try:
            sys.stdout.write(text)
            sys.stdout.flush()
        except OSError as exc:
            if not (isinstance(exc, BrokenPipeError) or (sys.platform == "win32" and exc.errno == errno.EINVAL)):
                raise
            devnull = os.open(os.devnull, os.O_WRONLY)
            try:
                os.dup2(devnull, sys.stdout.fileno())
            except (AttributeError, OSError, ValueError):
                pass
            finally:
                os.close(devnull)
    elif args.check or args.stale:
        try:
            findings = stale(args.root, None if args.stale else base_ref.resolve(args.root, args.base))
        except (HistoryError, OSError, ValueError) as error:
            print(f"did not check for stale fragments: {error}", file=sys.stderr)
            return 0
        for operation, file, fragment, commit in findings:
            print(f"{operation.fragment}:{operation.line}: warning: {stale_detail(operation, file, fragment, commit)}", file=sys.stderr)
    else:
        print(f"applied {len(fragments)} fragments to {len(texts)} debt files")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
