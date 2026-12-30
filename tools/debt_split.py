import argparse
import difflib
import errno
import io
import os
import posixpath
import re
import subprocess
import sys
from itertools import groupby
from pathlib import Path

from check_conventions import (
    BLOCK_START, DEBT as INDEX, FENCE, LIST_ITEM, debt_name, indented_code_lines, link_syntax,
)

DEBT_DIR = "docs/dev/debt"
HEADING = re.compile(r"^(#{1,6}) [ \t]*(.+?)(?:[ \t]+#+)?[ \t]*$")
THEMATIC_BREAK = re.compile(r"([-*_])(?:[ \t]*\1){2,}[ \t]*")
LINK = re.compile(r"\]\((?:<((?:[^<>\n\\]|\\.)*)>|([^)\s<][^)\s]*))(\s+(?:\"(?:[^\"\n\\]|\\.)*\"|'(?:[^'\n\\]|\\.)*'|\((?:[^)\n\\]|\\.)*\))\s*)?\)")


def paragraph_line(line, *, nested=False):
    content = line.lstrip()
    if nested:
        while not THEMATIC_BREAK.fullmatch(content):
            marker = LIST_ITEM.match(content) or re.match(r">[ \t]?", content)
            if not marker:
                break
            if marker.re is LIST_ITEM and len(marker[3]) > 4:
                return False
            content = content[marker.end():].lstrip()
    if content.startswith("#"):
        return not re.match(r"#{1,6}(?:[ \t]|$)", content)
    if content.startswith("<"):
        return not re.match(r"<(?:[!?]|/?[A-Za-z][A-Za-z0-9-]*(?:[ \t]|/?>|$))", content)
    return (bool(content) and not (content.startswith("|") and "|" in content[1:])
            and not BLOCK_START.match(content) and not THEMATIC_BREAK.fullmatch(content))


def entry_content(line):
    expanded = line.expandtabs(4)
    width = LIST_ITEM.match(expanded).end()
    if width > 5 or width == len(expanded):
        width = 2
    return " " * width, expanded[width:]


def list_fences(lines):
    fenced = {}
    columns = [0]
    closing = None
    for number, line in enumerate(lines, 1):
        expanded = line.expandtabs(4)
        if closing and (not line.strip() or expanded.startswith(" " * columns[-1])):
            fenced[number] = start
            if closing.fullmatch(expanded[columns[-1]:]):
                closing = None
            continue
        closing = None
        if not line.strip():
            continue
        indent = len(expanded) - len(expanded.lstrip(" "))
        while indent < columns[-1]:
            columns.pop()
        content = expanded[columns[-1]:]
        while (item := LIST_ITEM.match(content)) and not THEMATIC_BREAK.fullmatch(content):
            if len(item[3]) > 4:
                fenced[number] = number
                break
            width = item.end() if item[3] else item.end(2) + 1
            columns.append(columns[-1] + width)
            content = content[width:]
        match = FENCE.match(content)
        if match and (match[1][0] == "~" or "`" not in content[match.end():]):
            start = number
            fenced[number] = start
            closing = re.compile(r" {0,3}" + match[1][0] + "{" + str(len(match[1])) + r",}[ \t]*")
    return fenced


def parse(text):
    items = []
    section = None
    current = None
    block = None
    blanks = []
    text = text.replace("\r\n", "\n").replace("\r", "\n")
    lines = text.removesuffix("\n").split("\n")
    fenced = list_fences(lines)
    indented = indented_code_lines(text)
    for number, line in enumerate(lines, 1):
        if fenced.get(number, number) != number:
            items[-1][2].append(line)
            continue
        heading = HEADING.match(line)
        if heading:
            section = heading[2] if len(heading[1]) == 3 else section
            current = block = None
            items.append(["heading", section, [line]])
        elif line.startswith(("- ", "-\t")) and not THEMATIC_BREAK.fullmatch(line):
            current = ["entry", section, [line]]
            indent, first = entry_content(line)
            paragraph = not first.startswith("    ") and paragraph_line(first, nested=True)
            block = None
            items.append(current)
            blanks = []
        elif not line.strip():
            blanks.append(line)
        elif current and (line.expandtabs(4).startswith(indent)
                          or (not blanks and paragraph and paragraph_line(line))):
            current[2] += blanks + [line]
            indented_code = (blanks or not paragraph) and line.expandtabs(4).startswith(indent + "    ")
            paragraph = not indented_code and paragraph_line(line, nested=True)
            blanks = []
        else:
            current = None
            if block is not None and blanks:
                previous = number - len(blanks) - 1
                if previous in indented and number in indented:
                    block[2].extend(blanks)
                else:
                    block = None
            blanks = []
            if block is None:
                block = ["text", section, []]
                items.append(block)
            block[2].append(line)
    return [(kind, section, "\n".join(lines)) for kind, section, lines in items]


def markdown_blocks(text):
    lines = text.splitlines(keepends=True)
    content = [line.rstrip("\r\n") for line in lines]
    literal = set(list_fences(content))
    if content and content[0].startswith(("- ", "-\t")):
        indent, content[0] = entry_content(content[0])
        content[1:] = [line.expandtabs(4).removeprefix(indent) for line in content[1:]]
    for number in literal:
        content[number - 1] = ""
    literal.update(indented_code_lines("\n".join(content)))
    for code, group in groupby(enumerate(lines, 1), lambda item: item[0] in literal or not item[1].strip()):
        yield code, "".join(line for _, line in group)


def key(kind, text):
    if kind != "entry":
        return None
    return debt_name("\n".join(link_syntax(block) for code, block in markdown_blocks(text) if not code))


def relink_unfenced(text, source, destination):
    def replace(match):
        angled = match.group(1) is not None
        target = match.group(1) if angled else match.group(2)
        if re.match(r"^[A-Za-z][A-Za-z0-9+.-]*:|/", target):
            return match.group(0)
        path, _, anchor = target.partition("#")
        resolved = posixpath.normpath(posixpath.join(posixpath.dirname(source), path)) if path else source
        moved = posixpath.relpath(resolved, posixpath.dirname(destination)) + ("#" + anchor if anchor else "")
        title = match.group(3) or ""
        return "](<" + moved + ">" + title + ")" if angled else "](" + moved + title + ")"

    runs = list(re.finditer(r"`+", text))
    result = []
    position = 0
    index = 0

    while index < len(runs):
        opening = runs[index]
        opening_start = opening.start()
        delimiter = opening.group()

        preceding = text[:opening_start]
        backslashes = len(preceding) - len(preceding.rstrip("\\"))
        if backslashes % 2:
            opening_start += 1
            delimiter = delimiter[1:]
            if not delimiter:
                index += 1
                continue

        closing_index = next(
            (i for i in range(index + 1, len(runs))
             if runs[i].group() == delimiter),
            None,
        )

        if closing_index is None:
            index += 1
            continue

        closing = runs[closing_index]
        result.append(LINK.sub(replace, text[position:opening_start]))
        result.append(text[opening_start:closing.end()])
        position = closing.end()
        index = closing_index + 1

    result.append(LINK.sub(replace, text[position:]))
    return "".join(result)


def relink(text, source, destination):
    return "".join(block if code else relink_unfenced(block, source, destination)
                   for code, block in markdown_blocks(text))


def debt_file(name):
    return f"{DEBT_DIR}/{name}.md"


def separated(items):
    out = []
    for item in items:
        if out and not (out[-1].startswith("- ") and item.startswith("- ")):
            out.append("")
        out.append(item)
    return out


def render(title, sections, order, preamble=()):
    out = [title, ""]
    if preamble:
        out += separated(list(preamble)) + [""]
    for section in sorted(sections, key=lambda section: order.index(section) if section in order else len(order)):
        out += [f"### {section}", ""] + separated(sections[section]) + [""]
    return "\n".join(out)


def read_text(path, encoding="utf-8-sig"):
    try:
        return path.read_text(encoding=encoding)
    except UnicodeDecodeError as error:
        raise ValueError(f"{path}: {error}") from error


def read_debt(root, name):
    path = root / debt_file(name)
    sections = {}
    if path.exists():
        section = None
        for kind, item_section, text in parse(read_text(path)):
            if kind == "heading" and item_section and text.startswith("### "):
                section = item_section
                sections.setdefault(section, [])
            elif section and (kind != "heading" or text.startswith("#### ")):
                sections[section].append(text)
    return sections


def read_preamble(root, name):
    path = root / debt_file(name)
    lines = []
    if path.exists():
        for kind, item_section, text in parse(read_text(path)):
            if item_section is not None:
                break
            if kind == "heading" and text.startswith("# ") and not text.startswith("## "):
                continue
            lines.append(text)
    return lines


def write_lf(path, text):
    with open(path, "w", encoding="utf-8", newline="\n") as file:
        file.write(text)


def write_debt(root, name, sections, order, preamble=()):
    path = root / debt_file(name)
    sections = {section: entries for section, entries in sections.items() if entries}
    if not sections and not preamble:
        if path.exists():
            path.unlink()
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    write_lf(path, render(f"# {name} technical debt", sections, order, preamble))


def sections_of(text):
    return [section for kind, section, line in parse(text) if kind == "heading" and line.startswith("### ")]


def split(text):
    order = sections_of(text)
    index, files = [], {}
    for kind, section, item in parse(text):
        name = key(kind, item)
        if name is None:
            index.append((kind, item))
        else:
            files.setdefault(name, {}).setdefault(section, []).append(relink(item, INDEX, debt_file(name)))
    return index, files, order


def render_index(index):
    out = []
    for kind, item in index:
        if kind in ("heading", "text") and out and out[-1] != "":
            out.append("")
        out.append(item)
        if kind == "heading" or kind == "text":
            out.append("")
    return "\n".join(out).rstrip("\n") + "\n"


def index_note():
    return ("text", f"Entries about one library or component are in [debt](debt/), one file per library "
                    "or component, under the same sections as this page. Entries that belong to none stay here.")


def command_split(root):
    text = read_text(root / INDEX)
    index, files, order = split(text)
    if not files:
        sys.exit(f"{INDEX} has no entries to move")
    above = [item for kind, section, item in parse(text) if section is None and kind == "entry"]
    if above:
        sys.exit(f"{INDEX}: an entry is above the first ### section, so there is no section to file it under: {above[0].splitlines()[0][:100]}")
    plans = {}
    for name, sections in files.items():
        existing = read_debt(root, name)
        for section, entries in sections.items():
            existing.setdefault(section, []).extend(entries)
        plans[name] = (existing, read_preamble(root, name))
    if index_note() not in index:
        index.insert(1, index_note())
    new_index = render_index(index)
    for name, (existing, preamble) in plans.items():
        write_debt(root, name, existing, order, preamble)
    write_lf(root / INDEX, new_index)
    write_stdout("\n".join(sorted(debt_file(name) for name in files)) + "\n")


def git(root, *args, check=True):
    return subprocess.run(["git", *args], cwd=root, capture_output=True, text=True, encoding="utf-8", errors="replace", check=check).stdout


def apply_change(root, base, new, index_text):
    class Entry:
        def __init__(self, text):
            self.text = text

    order = sections_of(index_text) or sections_of(new)
    before = [(kind, section, item, key(kind, item)) for kind, section, item in parse(base) if kind == "entry" and key(kind, item)]
    after = [(kind, section, item, key(kind, item)) for kind, section, item in parse(new) if kind == "entry" and key(kind, item)]
    files = {}
    preambles = {}

    def load(name):
        if name not in files:
            preambles[name] = read_preamble(root, name)
            files[name] = {section: [Entry(text) for text in entries]
                           for section, entries in read_debt(root, name).items()}
        return files[name]

    matcher = difflib.SequenceMatcher(None, [entry[1:3] for entry in before], [entry[1:3] for entry in after], autojunk=False)
    operations = matcher.get_opcodes()
    names = {entry[3] for tag, i1, i2, j1, j2 in operations if tag != "equal"
             for entry in before[i1:i2] + after[j1:j2]}
    available = {}
    for name in names:
        for section, entries in load(name).items():
            for entry in entries:
                available.setdefault((name, section, entry.text), []).append(entry)
    available = {key: iter(entries) for key, entries in available.items()}
    originals = [next(available.get((name, section, relink(item, INDEX, debt_file(name))), iter(())), None)
                 for _, section, item, name in before]
    resolved = [None] * len(after)

    def locate(index):
        _, section, item, name = before[index]
        entries = load(name).get(section, [])
        original = originals[index]
        if original is None or original not in entries:
            raise LookupError(f"{debt_file(name)}: entry not found under '{section}': {item.splitlines()[0][:100]}")
        return entries, entries.index(original)

    def insert(index, anchor):
        _, section, item, name = after[index]
        entries = load(name).setdefault(section, [])
        moved = Entry(relink(item, INDEX, debt_file(name)))
        position = 0 if anchor is None else len(entries)
        if anchor is not None:
            anchored = resolved[anchor]
            if anchored in entries:
                position = entries.index(anchored) + 1
        entries.insert(position, moved)
        resolved[index] = moved

    for tag, i1, i2, j1, j2 in operations:
        if tag == "equal":
            resolved[j1:j2] = originals[i1:i2]
            continue
        removed, added = before[i1:i2], after[j1:j2]
        kept_old, kept_new = set(), set()
        for offset, (old, fresh) in enumerate(zip(removed, added)):
            if old[1] == fresh[1] and old[3] == fresh[3]:
                entries, position = locate(i1 + offset)
                entries[position].text = relink(fresh[2], INDEX, debt_file(fresh[3]))
                resolved[j1 + offset] = entries[position]
                kept_old.add(offset)
                kept_new.add(offset)
        for offset, old in enumerate(removed):
            if offset not in kept_old:
                entries, position = locate(i1 + offset)
                del entries[position]
        for offset, fresh in enumerate(added):
            if offset in kept_new:
                continue
            anchor = next((index for index in range(j1 + offset - 1, -1, -1)
                           if after[index][1] == fresh[1] and after[index][3] == fresh[3]), None)
            insert(j1 + offset, anchor)
    for name, sections in files.items():
        write_debt(root, name, {section: [entry.text for entry in entries]
                                for section, entries in sections.items()}, order, preambles[name])
    return sorted(debt_file(name) for name in files)


def unkeyed(text):
    return "\n".join(item for kind, _, item in parse(text) if key(kind, item) is None)


def command_resolve(root):
    stages = {}
    for line in git(root, "ls-files", "-u", "--", INDEX).splitlines():
        meta, _ = line.split("\t", 1)
        _, sha, stage = meta.split()
        stages[stage] = sha
    if not {"1", "2", "3"} <= set(stages):
        sys.exit(f"{INDEX} is not in a three-way conflict")
    base, ours, theirs = (git(root, "cat-file", "-p", stages[stage]) for stage in "123")
    if unkeyed(base) != unkeyed(theirs):
        sys.exit(f"{INDEX}: the change also edits lines that stay in {INDEX}; resolve those by hand")
    try:
        touched = apply_change(root, base, theirs, ours)
    except LookupError as error:
        sys.exit(str(error))
    write_lf(root / INDEX, ours)
    git(root, "add", "--", INDEX, *touched)
    write_stdout("\n".join(touched) + "\n")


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
    parser = argparse.ArgumentParser(description=f"Split {INDEX} into one file per library or component, and move entries of a change made before the split")
    parser.add_argument("command", choices=("split", "resolve"),
                        help=f"split: move the entries of {INDEX} into {DEBT_DIR}/; resolve: during a rebase stopped on {INDEX}, apply the stopped commit's entry changes to {DEBT_DIR}/ and stage them")
    args = parser.parse_args(argv)
    try:
        root = Path(git(Path.cwd(), "rev-parse", "--show-toplevel").removesuffix("\n"))
        if os.name == "nt" and not root.is_dir():
            root = (Path.cwd() / git(Path.cwd(), "rev-parse", "--show-cdup").strip()).resolve()
    except subprocess.CalledProcessError as error:
        parser.error(f"not a git repository: {error}")
    except OSError as error:
        parser.error(f"cannot run git: {error}")
    try:
        command_split(root) if args.command == "split" else command_resolve(root)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
