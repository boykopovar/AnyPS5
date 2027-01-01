import argparse
import codecs
import collections
import functools
import re
import subprocess
import sys
from pathlib import Path

CANDIDATES = ("refs/remotes/upstream/main", "refs/remotes/origin/main", "refs/heads/main")
NO_NEWLINE = "\\ No newline at end of file"


def git(root, *arguments, raw=False):
    result = subprocess.run(["git", "-C", str(root), "-c", "core.quotePath=false", *arguments],
                            capture_output=True, encoding=None if raw else "utf-8", errors=None if raw else "replace")
    if result.returncode:
        stderr = result.stderr.decode("utf-8", "replace") if raw else result.stderr
        raise RuntimeError(f"git {' '.join(arguments[:2])} failed: {stderr.strip()}")
    return result.stdout


def repository_location(root):
    original = Path(root)
    current = Path.cwd()
    for index, part in enumerate(original.parts):
        if index == 0 and original.anchor:
            current = Path(original.anchor)
        elif part == "..":
            current = current.resolve().parent
        elif part not in ("", "."):
            current = current / part
            if not current.is_dir():
                raise ValueError(f"{original}: repository directory does not exist")
    return current.resolve()


def default_onto(root, name=None):
    if name:
        return name
    location = repository_location(root)
    for candidate in CANDIDATES:
        found = subprocess.run(["git", "-C", str(location), "rev-parse", "--verify", "--quiet", f"{candidate}^0"],
                               capture_output=True, encoding="utf-8", errors="replace")
        if found.returncode == 0:
            return candidate
        if found.returncode != 1:
            detail = found.stderr.strip() or f"exit status {found.returncode}"
            raise ValueError(f"{location}: Git could not resolve the base branch: {detail}")
    raise ValueError(f"{location}: no base branch found ({', '.join(CANDIDATES)}); fetch the upstream remote or pass --onto")


def people(root, base, tip):
    lines = git(root, "log", "--no-merges", "--no-show-signature", "--format=%an <%ae>%x1f%s", f"{base}..{tip}", "--", raw=True).split(b"\n")
    return collections.Counter(line.decode("utf-8", "surrogateescape") for line in lines if line)


def display_commit_text(text, limit=120):
    escaped = []
    for character in text:
        code = ord(character)
        if character == "\n":
            escaped.append("\\n")
        elif character == "\r":
            escaped.append("\\r")
        elif character == "\t":
            escaped.append("\\t")
        elif not character.isprintable():
            escaped.append(f"\\u{code:04x}" if code <= 0xffff else f"\\U{code:08x}")
        else:
            escaped.append(character)
    displayed = "".join(escaped)
    if len(displayed) > limit:
        marker = f"... <{len(displayed)} chars>"
        displayed = displayed[:limit - len(marker)] + marker
    return displayed


def people_differences(old_people, new_people):
    differences = []
    for label, entries in (("missing", old_people - new_people), ("extra", new_people - old_people)):
        for pair, count in sorted(entries.items()):
            author, _, subject = pair.partition("\x1f")
            differences.append(f"{label} {count}x: {display_commit_text(author)} — {display_commit_text(subject)}")
    return differences


def patch_path(header, prefix):
    path = header[4:].removesuffix("\t")
    if path.startswith('"') and path.endswith('"'):
        path = codecs.escape_decode(path[1:-1].encode("utf-8", "surrogateescape"))[0].decode("utf-8", "surrogateescape")
    return path[len(prefix):] if path.startswith(prefix) else None


def diff_lines(root, base, tip):
    added = collections.defaultdict(collections.Counter)
    deleted = collections.defaultdict(collections.Counter)
    positions = collections.defaultdict(lambda: collections.defaultdict(list))
    old_path, new_path, in_hunk = None, None, False
    old_line = 0
    diff = git(root, "diff", "-U0", "--no-renames", "--no-relative", "--no-color", "--no-ext-diff", "--no-textconv",
               "--ignore-submodules=none", "--submodule=short", "--src-prefix=a/", "--dst-prefix=b/",
               "--output-indicator-new=+", "--output-indicator-old=-", "--output-indicator-context= ",
               base, tip, "--", raw=True)
    lines = diff.decode("utf-8", "surrogateescape").split("\n")
    for index, line in enumerate(lines):
        if line.startswith("diff --git "):
            old_path, new_path, in_hunk = None, None, False
        elif not in_hunk and line.startswith("--- "):
            old_path = patch_path(line, "a/")
        elif not in_hunk and line.startswith("+++ "):
            new_path = patch_path(line, "b/")
        elif line.startswith("@@"):
            in_hunk = True
            header = re.match(r"@@ -(\d+)(?:,\d+)? ", line)
            old_line = int(header.group(1)) if header else 0
        elif in_hunk and line.startswith("+") and new_path is not None:
            text = line[1:]
            if lines[index + 1:index + 2] == [NO_NEWLINE]:
                text += "\n" + NO_NEWLINE
            added[new_path][text] += 1
        elif in_hunk and line.startswith(" ") and old_path is not None:
            old_line += 1
        elif in_hunk and line.startswith("-") and old_path is not None:
            text = line[1:]
            deleted[old_path][text] += 1
            if old_line:
                positions[old_path][text].append(old_line)
            old_line += 1
    return added, deleted, positions


def changed_lines(root, base, tip):
    added, deleted, _ = diff_lines(root, base, tip)
    return added, deleted


def added_hunks(root, base, tip):
    hunks = collections.defaultdict(lambda: collections.defaultdict(list))
    positions = collections.defaultdict(lambda: collections.defaultdict(list))
    new_path, in_hunk, old_range, new_line = None, False, None, 0
    diff = git(root, "diff", "-U0", "--inter-hunk-context=0", "--no-renames", "--no-relative", "--no-color", "--no-ext-diff", "--no-textconv",
               "--ignore-submodules=none", "--submodule=short", "--src-prefix=a/", "--dst-prefix=b/",
               "--output-indicator-new=+", "--output-indicator-old=-", "--output-indicator-context= ",
               base, tip, "--", raw=True)
    lines = diff.decode("utf-8", "surrogateescape").split("\n")
    for index, line in enumerate(lines):
        if line.startswith("diff --git "):
            new_path, in_hunk, old_range = None, False, None
        elif not in_hunk and line.startswith("+++ "):
            new_path = patch_path(line, "b/")
        elif line.startswith("@@"):
            in_hunk = True
            old_token, new_token = line.split()[1:3]
            old_start, separator, count = old_token[1:].partition(",")
            old_range = int(old_start), int(count) if separator else 1
            new_start, _, _ = new_token[1:].partition(",")
            new_line = int(new_start)
        elif in_hunk and line.startswith("+") and new_path is not None:
            text = line[1:]
            if lines[index + 1:index + 2] == [NO_NEWLINE]:
                text += "\n" + NO_NEWLINE
            hunks[new_path][old_range].append(text)
            positions[new_path][old_range].append(new_line)
            new_line += 1
    return hunks, positions


def deleted_line_numbers(root, base, tip):
    deleted = collections.defaultdict(set)
    old_path, in_hunk, old_line = None, False, 0
    diff = git(root, "diff", "-U0", "--inter-hunk-context=0", "--no-renames", "--no-relative", "--no-color", "--no-ext-diff", "--no-textconv",
               "--ignore-submodules=none", "--submodule=short", "--src-prefix=a/", "--dst-prefix=b/",
               "--output-indicator-new=+", "--output-indicator-old=-", "--output-indicator-context= ",
               base, tip, "--", raw=True)
    lines = diff.decode("utf-8", "surrogateescape").split("\n")
    for line in lines:
        if line.startswith("diff --git "):
            old_path, in_hunk = None, False
        elif not in_hunk and line.startswith("--- "):
            old_path = patch_path(line, "a/")
        elif line.startswith("@@"):
            in_hunk = True
            token = line.split(maxsplit=2)[1][1:]
            old_line = int(token.partition(",")[0])
        elif in_hunk and line.startswith("-") and old_path is not None:
            deleted[old_path].add(old_line)
            old_line += 1
    return deleted

def changed_line_ranges(root, base, tip):
    ranges = collections.defaultdict(list)
    new_path = None
    in_hunk = False
    diff = git(root, "diff", "-U0", "--inter-hunk-context=0", "--no-renames", "--no-relative", "--no-color", "--no-ext-diff", "--no-textconv",
               "--ignore-submodules=none", "--submodule=short", "--src-prefix=a/", "--dst-prefix=b/",
               "--output-indicator-new=+", "--output-indicator-old=-", "--output-indicator-context= ",
               base, tip, "--", raw=True)
    for line in diff.decode("utf-8", "surrogateescape").split("\n"):
        if line.startswith("diff --git "):
            new_path = None
            in_hunk = False
        elif not in_hunk and line.startswith("+++ "):
            new_path = patch_path(line, "b/")
        elif line.startswith("@@") and new_path is not None:
            in_hunk = True
            old_token, new_token = line.split()[1:3]
            old_start, old_separator, old_count = old_token[1:].partition(",")
            _, new_separator, new_count = new_token[1:].partition(",")
            ranges[new_path].append((int(old_start), int(old_count) if old_separator else 1,
                                     int(new_count) if new_separator else 1))
    return ranges


def line_after_diff(line_number, ranges):
    offset = 0
    for old_start, old_count, new_count in ranges:
        if old_count == 0:
            if line_number > old_start:
                offset += new_count
        elif line_number < old_start:
            break
        elif line_number < old_start + old_count:
            return None
        else:
            offset += new_count - old_count
    return line_number + offset


def addition_order_differences(root, old_base, old, new_base, new, expected_added, new_added, credited_order):
    original, original_positions = added_hunks(root, old_base, old)
    rebased, rebased_positions = added_hunks(root, new_base, new)
    line_ranges = changed_line_ranges(root, new_base, new)
    problems = []
    for path in original:
        credits = credited_order.get(path, {})
        if not credits:
            continue
        if expected_added.get(path, collections.Counter()) != new_added.get(path, collections.Counter()):
            continue
        positions_by_text = collections.defaultdict(list)
        branch_tokens = []
        branch_text_by_position = {}
        for old_range, lines in original.get(path, {}).items():
            for text, branch_position in zip(lines, original_positions[path][old_range]):
                branch_tokens.append((branch_position, text))
                branch_text_by_position[branch_position] = text
        for old_range, lines in rebased.get(path, {}).items():
            for text, position in zip(lines, rebased_positions[path][old_range]):
                positions_by_text[text].append(position)
        credited_positions = {}
        valid = True
        for branch_position, upstream_position in credits.items():
            if branch_position not in branch_text_by_position:
                valid = False
                break
            position = line_after_diff(upstream_position, line_ranges.get(path, ()))
            if position is None:
                valid = False
                break
            credited_positions[branch_position] = position
        if not valid:
            continue
        for positions in positions_by_text.values():
            positions.sort()
        next_position = collections.defaultdict(int)
        tokens = []
        for branch_position, text in sorted(branch_tokens):
            if branch_position in credited_positions:
                position = credited_positions[branch_position]
            else:
                positions = positions_by_text.get(text, ())
                index = next_position[text]
                if index >= len(positions):
                    valid = False
                    break
                position = positions[index]
                next_position[text] += 1
            tokens.append((branch_position, position))
        if not valid or any(next_position[text] != len(positions)
                            for text, positions in positions_by_text.items()):
            continue
        if any(before[1] >= after[1] for before, after in zip(tokens, tokens[1:])):
            problems.append(f"{path}: branch-added lines are out of order after rebase")
    return problems


def prefix_suffix_overlaps(pattern, sequence):
    if not pattern:
        return []
    prefix = [0] * len(pattern)
    for index in range(1, len(pattern)):
        matched = prefix[index - 1]
        while matched and pattern[index] != pattern[matched]:
            matched = prefix[matched - 1]
        if pattern[index] == pattern[matched]:
            matched += 1
        prefix[index] = matched
    matched = 0
    for value in sequence:
        while matched and (matched == len(pattern) or pattern[matched] != value):
            matched = prefix[matched - 1]
        if pattern[matched] == value:
            matched += 1
    overlaps = []
    while matched:
        overlaps.append(matched)
        matched = prefix[matched - 1]
    return overlaps


def additions_satisfied_upstream(root, old_base, old, new_base):
    if old_base == new_base:
        return {}, {}, {}, {}
    original, original_positions = added_hunks(root, old_base, old)
    upstream, upstream_positions = added_hunks(root, old_base, new_base)
    satisfied = collections.defaultdict(collections.Counter)
    credited = collections.defaultdict(set)
    credited_order = collections.defaultdict(dict)
    ambiguous = collections.defaultdict(collections.Counter)
    for path, hunks in original.items():
        upstream_hunks = upstream.get(path, {})
        if not upstream_hunks:
            continue
        upstream_by_start = collections.defaultdict(list)
        upstream_by_end = collections.defaultdict(list)
        for upstream_range, upstream_lines in upstream_hunks.items():
            upstream_start, upstream_count = upstream_range
            if upstream_count:
                upstream_by_start[upstream_start].append((upstream_range, upstream_lines))
                upstream_by_end[upstream_start + upstream_count - 1].append((upstream_range, upstream_lines))

        for branch_range, lines in sorted(hunks.items()):
            upstream_lines = upstream_hunks.get(branch_range)
            if upstream_lines is not None:
                if lines == upstream_lines:
                    branch_line_positions = original_positions[path][branch_range]
                    upstream_line_positions = upstream_positions[path][branch_range]
                    for text, branch_position, upstream_position in zip(lines, branch_line_positions,
                                                                         upstream_line_positions):
                        satisfied[path][text] += 1
                        credited[path].add(upstream_position)
                        credited_order[path][branch_position] = upstream_position
                else:
                    ambiguous[path].update(lines)
                continue

            start, count = branch_range
            if count:
                continue
            for _, candidate_lines in upstream_by_start.get(start + 1, ()):
                overlaps = prefix_suffix_overlaps(candidate_lines, lines)
                if overlaps:
                    ambiguous[path].update(lines[-max(overlaps):])
            for _, candidate_lines in upstream_by_end.get(start, ()):
                overlaps = prefix_suffix_overlaps(lines, candidate_lines)
                if overlaps:
                    ambiguous[path].update(lines[:max(overlaps)])
    return satisfied, credited, credited_order, ambiguous

def differences(old, new, deleted=False):
    problems = []
    for path in sorted(set(old) | set(new)):
        before, after = old.get(path, collections.Counter()), new.get(path, collections.Counter())
        for text, count in sorted((before - after).items()):
            description = "a deleted line is missing" if deleted else "an added line is missing"
            problems.append(f"{path}: {description} ({count}x): {shown(text)}")
        for text, count in sorted((after - before).items()):
            description = "a line is deleted that the branch did not delete" if deleted else "a line is added that the branch did not add"
            problems.append(f"{path}: {description} ({count}x): {shown(text)}")
    return problems


def text_only(lines):
    return collections.Counter(text.partition("\n")[0] for text in lines.elements())


def shown(text):
    text, unterminated, _ = text.partition("\n")
    if len(text) > 100:
        text = f"{text[:60]}... <{len(text)} chars> ...{text[-32:]}"
    return text.replace("\r", "\\r") + (" (no newline at end of file)" if unterminated else "")


Change = collections.namedtuple("Change", "old_mode new_mode old_blob new_blob binary")


def changed_files(root, base, tip):
    fields = iter(git(root, "diff", "--raw", "--numstat", "-z", "--no-abbrev", "--no-renames", "--no-relative",
                      "--no-ext-diff", "--no-textconv", "--ignore-submodules=none", "--submodule=short",
                      base, tip, "--", raw=True).split(b"\0"))
    files = {}
    for field in fields:
        if field.startswith(b":"):
            old_mode, new_mode, old_blob, new_blob = field[1:].split()[:4]
            files[next(fields)] = Change(old_mode.decode("ascii"), new_mode.decode("ascii"), old_blob, new_blob, False)
        elif field:
            added, deleted, path = field.split(b"\t", 2)
            if added == deleted == b"-":
                files[path] = files[path]._replace(binary=True)
    return files


def changed_modes(files):
    return {path: (change.old_mode, change.new_mode) for path, change in files.items() if change.old_mode != change.new_mode}


def mode_differences(files, old_base, old, new_base, new):
    old_modes = changed_modes(files(old_base, old))
    new_modes = changed_modes(files(new_base, new))
    upstream_modes = changed_modes(files(old_base, new_base)) if old_modes and old_base != new_base else {}
    problems = []
    for path in sorted(old_modes.keys() | new_modes.keys()):
        if path in old_modes:
            before, expected = old_modes[path]
            base_mode = upstream_modes.get(path, (before, before))[1]
            actual = new_modes.get(path, (base_mode, base_mode))[1]
        else:
            expected, actual = new_modes[path]
        if expected != actual:
            name = path.decode("utf-8", "backslashreplace")
            problems.append(f"{name}: file mode {actual}, expected {expected}")
    return problems


def changed_blobs(files):
    return {path: (change.old_blob, change.new_blob) for path, change in files.items()}


def binary_differences(files, old_base, old, new_base, new):
    paths = {path for base, tip in ((old_base, old), (new_base, new)) for path, change in files(base, tip).items() if change.binary}
    if not paths:
        return []
    original = changed_blobs(files(old_base, old))
    rebased = changed_blobs(files(new_base, new))
    upstream = changed_blobs(files(old_base, new_base)) if old_base != new_base else {}
    problems = []
    for path in sorted(paths):
        name = path.decode("utf-8", "backslashreplace")
        if path not in original:
            problems.append(f"{name}: new binary change requires manual review")
            continue
        before, expected = original[path]
        new_base_blob = upstream[path][1] if path in upstream else before
        actual = rebased[path][1] if path in rebased else new_base_blob
        if actual != expected:
            problems.append(f"{name}: binary content differs; manual review required")
    return problems


def unchanged_base_content_differences(files, old_base, old, new_base, new):
    original = changed_blobs(files(old_base, old))
    rebased = changed_blobs(files(new_base, new))
    problems = []
    for path in sorted(original.keys() & rebased.keys()):
        before, expected = original[path]
        after, actual = rebased[path]
        if before == after and expected != actual:
            name = path.decode("utf-8", "backslashreplace")
            problems.append(f"{name}: rebased content differs although the base content is unchanged")
    return problems


def expected_deletions(deleted, positions, upstream_added, upstream_deleted, upstream_positions):
    expected = {}
    for path, lines in deleted.items():
        upstream = upstream_deleted.get(path, collections.Counter()) - text_only(upstream_added.get(path, collections.Counter()))
        branch_positions = positions.get(path, {})
        credited_positions = upstream_positions.get(path, {})
        remaining = collections.Counter()
        for text, count in lines.items():
            credits = min(count, upstream.get(text, 0),
                          len(set(branch_positions.get(text, ())) & set(credited_positions.get(text, ()))))
            if count > credits:
                remaining[text] = count - credits
        expected[path] = remaining
    return expected


def unique_merge_base(root, first, second, side):
    result = subprocess.run(["git", "-C", str(root), "merge-base", "--all", first, second],
                            capture_output=True, encoding="utf-8", errors="replace")
    candidates = result.stdout.splitlines()
    if result.returncode == 1 or (result.returncode == 0 and not candidates):
        raise RuntimeError(f"{side}: histories have no common merge base between {first} and {second}")
    if result.returncode:
        raise RuntimeError(f"git merge-base --all failed: {result.stderr.strip() or result.returncode}")
    if len(candidates) > 1:
        raise RuntimeError(f"{side}: ambiguous merge base between {first} and {second}; candidates: "
                           + ", ".join(candidates))
    return candidates[0]


def is_ancestor(root, ancestor, descendant):
    result = subprocess.run(["git", "-C", str(root), "merge-base", "--is-ancestor", ancestor, descendant],
                            capture_output=True, encoding="utf-8", errors="replace")
    if result.returncode == 0:
        return True
    if result.returncode == 1:
        return False
    raise RuntimeError(f"git merge-base --is-ancestor failed: "
                       f"{result.stderr.strip() or result.returncode}")


def verify(root, old, new, onto, require_onto_ancestor=False):
    old, new, onto_commit = (git(root, "rev-parse", "--verify", "--end-of-options", f"{ref}^0").strip()
                             for ref in (old, new, onto))
    old_base = unique_merge_base(root, old, onto_commit, "old branch")
    new_base = unique_merge_base(root, new, onto_commit, "new branch")
    problems = []
    if require_onto_ancestor and not is_ancestor(root, onto_commit, new):
        problems.append(f"new tip {new} does not contain requested base {onto_commit}")
    old_people, new_people = people(root, old_base, old), people(root, new_base, new)
    if old_people != new_people:
        problems.append("authors or subjects differ between the old and the new commits")
        problems.extend(people_differences(old_people, new_people))
    count_old, count_new = sum(old_people.values()), sum(new_people.values())
    if count_old != count_new:
        problems.append(f"the branch has {count_new} commits on {onto}, and had {count_old} on its old base")
    old_added, old_deleted, old_positions = diff_lines(root, old_base, old)
    new_added, new_deleted, _ = diff_lines(root, new_base, new)
    upstream_added, upstream_deleted, upstream_positions = diff_lines(root, old_base, new_base) if old_deleted else ({}, {}, {})
    satisfied_added, credited_upstream, credited_order, ambiguous_added = additions_satisfied_upstream(root, old_base, old, new_base) if old_added else ({}, {}, {}, {})
    expected_added = {
        path: lines - satisfied_added.get(path, collections.Counter())
        for path, lines in old_added.items()
    }
    problems += differences(expected_added, new_added)
    for path, lines in ambiguous_added.items():
        missing = expected_added.get(path, collections.Counter()) - new_added.get(path, collections.Counter())
        if lines & missing:
            problems.append(f"{path}: overlapping upstream additions make branch preservation ambiguous; manual review required")
    problems += addition_order_differences(root, old_base, old, new_base, new, expected_added, new_added, credited_order)
    if credited_upstream:
        removed_upstream = deleted_line_numbers(root, new_base, new)
        for path, line_numbers in credited_upstream.items():
            for line_number in sorted(line_numbers & removed_upstream.get(path, set())):
                problems.append(f"{path}: an upstream-added line credited for a branch addition was removed at line {line_number}")
    problems += differences(expected_deletions(old_deleted, old_positions, upstream_added, upstream_deleted, upstream_positions), new_deleted, deleted=True)
    files = functools.cache(functools.partial(changed_files, root))
    problems += mode_differences(files, old_base, old, new_base, new)
    problems += binary_differences(files, old_base, old, new_base, new)
    if not problems:
        problems += unchanged_base_content_differences(files, old_base, old, new_base, new)
    return old_base, count_old, count_new, problems


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="check that a rebased branch kept its added and deleted lines, Git-classified binary contents, file modes, authors and commits")
    parser.add_argument("old", help="the branch or commit before the rebase")
    parser.add_argument("new", help="the branch or commit after the rebase")
    parser.add_argument("--onto", help="the branch the new commits sit on (default: upstream/main, then origin/main, then main)")
    parser.add_argument("--require-onto-ancestor", action="store_true",
                        help="require the resolved --onto commit to be an ancestor of the new tip; use a pinned commit")
    parser.add_argument("--repo", type=Path, default=Path("."), help="the repository to check (default: the current directory)")
    args = parser.parse_args(argv)
    try:
        repository = repository_location(args.repo)
        onto = default_onto(repository, args.onto)
        old_base, count_old, count_new, problems = verify(
            repository, args.old, args.new, onto, require_onto_ancestor=args.require_onto_ancestor
        )
    except (OSError, RuntimeError, ValueError) as error:
        parser.error(str(error))
    print(f"{args.new} rebases {args.old} onto {onto} (old base {old_base[:10]}): {count_old} commits before, {count_new} after")
    for problem in problems:
        print(f"error: {problem}")
    if problems:
        print(f"{len(problems)} difference(s) require review")
        return 1
    print("all added and deleted lines, Git-classified binary contents, file modes, authors and commits are kept")
    return 0


if __name__ == "__main__":
    sys.exit(main())
