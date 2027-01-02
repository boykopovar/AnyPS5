import argparse
import bisect
import functools
import html
import io
import itertools
import json
import os
import posixpath
import re
import subprocess
import sys
import tempfile
import tokenize
import unicodedata
from collections import Counter, defaultdict
from pathlib import Path, PurePosixPath
from urllib.parse import unquote

sys.path.insert(0, str(Path(__file__).resolve().parent))
from nid_names import CPP_TOKEN, NID_POSTFIX, compute_nid, source_aliases
import base_ref
import env_reference

RULES = {
    "comment": ("error", "docs/dev/CONVENTIONS.md", "Comments are only for technical debt, so they need a change to docs/dev/TechnicalDebt.md or docs/dev/debt/ in the same pull request; #endif and namespace ends are always allowed"),
    "silent-stub": ("error", "CONTRIBUTING.md#code", "Unimplemented exports call NotImplemented_nid_no_patch(__func__); silent stubs are listed under Silent stubs in docs/dev/debt/<library>.md, by their file or by name with a path in their library"),
    "debt-file": ("error", "CONTRIBUTING.md#documentation", "Technical debt about one library or component goes in docs/dev/debt/<name>.md, named after the first core/ path it links: <library> for core/libs/prx/<library>, otherwise <component> for core/<component>; entries that link neither stay in docs/dev/TechnicalDebt.md"),
    "duplicate-export": ("error", "CONTRIBUTING.md#code", "Already exported by another library: remove the copy, or use APS5_DUMMY_FUN if nothing is left"),
    "duplicate-nid": ("error", "CONTRIBUTING.md#code", "Two exports in one library patch to the same NID; the NID patcher fails the build with duplicate patched export name"),
    "unknown-nid": ("error", "CONTRIBUTING.md#code", "An Unknown export has the NID of a symbol in core/libs/prx, so the NID is not unknown: name the export after that symbol, or give an AnyPS5 helper the _nid_no_patch suffix"),
    "system-dependency": ("error", "CONTRIBUTING.md#code", "Third-party code is a submodule under 3rdparty/ built from source, not found on the system"),
    "title-specific": ("error", "CONTRIBUTING.md#code", "Implement the general behaviour, not what one title needs; title-specific code belongs in its sce_module"),
    "extension": ("error", "CONTRIBUTING.md#code", "Avoid non-standard extensions where standard C++ is enough"),
    "alignment": ("error", "CONTRIBUTING.md#code", "MinGW GCC rejects static objects aligned above 8192 bytes; align a larger block at run time inside a bigger buffer"),
    "heap-table": ("error", "CONTRIBUTING.md#code", "ApplicationHeapRegister_nid_no_patch copies 10 allocator entries: pass a table of 10, the entries you do not use null"),
    "notes-file": ("error", "CONTRIBUTING.md#branches-and-pull-requests", "Notes, investigation and agent files go in the pull request, not in the repository; only the root AGENTS.md is allowed"),
    "binary": ("error", "docs/dev/CONVENTIONS.md", "Only UTF-8 text files in the repository; images go in the gist comments"),
    "ci-gate": ("error", "CONTRIBUTING.md#build-and-test", "A job that runs for pull requests needs a file filter: paths on the pull_request trigger, or needs eligibility and an if on its outputs"),
    "doc-link": ("error", "CONTRIBUTING.md#documentation", "Relative link to a file that does not exist"),
    "doc-anchor": ("error", "CONTRIBUTING.md#documentation", "The #fragment of a link to a Markdown file does not match any heading of that file"),
    "commit-subject": ("error", "docs/dev/CONVENTIONS.md", "Commit subject is not Conventional Commits"),
    "pr-title": ("error", "docs/dev/CONVENTIONS.md", "Pull request title is not Conventional Commits"),
    "pr-template": ("error", ".github/pull_request_template.md", "Fill in the pull request template"),
    "env-reference": ("error", "docs/dev/ENVIRONMENT.md", "Every APS5_* or ANYPS5_* name a pull request adds to the code has a row in docs/dev/ENVIRONMENT.md, a row whose name the pull request stops reading is removed, and a row the pull request removes is no longer read"),
    "debt-length": ("warning", "CONTRIBUTING.md#documentation", "Technical debt entry over 1000 characters: state the gap first (what differs from the console, what is unverified, what throws) and keep only the behaviour it needs"),
    "debt-labels": ("warning", "docs/dev/TechnicalDebt.md", "Unknown label in a technical debt entry's Labels: trailer, which ends the entry; the labels are console, firmware, gpu, title, code, no-test, tested, windows, macos and linux"),
    "debt-fragment": ("error", "docs/dev/TechnicalDebt.md#fragments", "A debt fragment in docs/dev/debt/changes/ must apply: each '## change' or '## remove' names text that occurs in exactly one entry of its '# <library>' file, and no other fragment changes the same entry; check with python3 tools/debt_fold.py --check"),
    "debt-stale": ("warning", "docs/dev/TechnicalDebt.md#fragments", "A pending debt fragment replaces an entry that changed after the fragment was written: read both and correct the fragment"),
}

CPP = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl", ".ipp"}
ENV_CPP = CPP | {".inc", ".tpp"}
ASSEMBLY = {".S", ".s", ".asm"}
IMAGES = {".png", ".jpg", ".jpeg", ".gif", ".bmp", ".svg", ".webp", ".ico", ".tga", ".dds"}
NOTES = {".md", ".markdown", ".rst", ".log", ".patch", ".diff"}
AGENT_FILES = {
    "agents.md", "claude.md", "gemini.md", ".cursorrules", "copilot-instructions.md",
    ".windsurfrules", "windsurf.md", "chatgpt.md", ".chatgptrules", ".aider.conf.yml",
    "agent.md", "agents.override.md", "claude.local.md", "qwen.md", "warp.md",
    ".clinerules", ".goosehints", ".rules",
}
AGENT_FOLDERS = {
    ".claude", ".clinerules", ".cursor", ".devin", ".gemini", ".junie", ".kiro", ".qwen", ".windsurf",
    ".github/instructions",
}
DEBT = "docs/dev/TechnicalDebt.md"
DEBT_DIR = "docs/dev/debt/"
DEBT_CHANGES = DEBT_DIR + "changes/"
DEBT_TARGET = re.compile(r"\]\((?:\.\./)+(core/[^)#\s]+)")
DEBT_ENTRY_LIMIT = 1000
DEBT_LABELS = {
    "closer": ("console", "firmware", "gpu", "title", "code"),
    "test": ("no-test", "tested"),
    "platform": ("windows", "macos", "linux"),
}
DEBT_LABEL_TRAILER = re.compile(r"\bLabels:[ \t]*([^\n]*?)\.?[ \t]*$", re.M)

CONVENTIONAL = re.compile(r"^(feat|fix|docs|style|refactor|perf|test|build|ci|chore|revert)(\([^)]+\))?!?: \S")
STRINGS = re.compile(r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'')
DIRECTIVE = re.compile(r"^[\s\ufeff]*#\s*(?:(?:if|ifdef|ifndef|elif|elifdef|elifndef|else|endif|define|undef|include|include_next|import|error|warning|pragma|line|ident|sccs|assert|unassert)\b|$)")
ALLOWED_COMMENT = re.compile(r"^\s*(#\s*endif\b|}\s*;?\s*//\s*(end\s+)?namespace\b)")
LICENSE_MARKER = re.compile(
    r"SPDX-License-Identifier"
    r"|Copyright\s*(?:\([cC]\)|©|\d{4})"
    r"|Permission is hereby granted"
    r"|Permission to use,? copy,? modify"
    r"|Redistribution and use in source and binary forms",
    re.I)
CMAKE_TOKEN = re.compile(r'\[(=*)\[.*?\]\1\]|"(?:\\.|[^"\\])*"|(?P<comment>#\[(?P<level>=*)\[.*?\](?P=level)\]|#[^\n]*)|\\.', re.S)
EXPORT = re.compile(r"\bAPS5_VABI\s+(\w+)\s*\(")
IDENTIFIER = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
NID_SOURCES = r"APS5_EXPORT|APS5_VABI|_nid_postfix|ASM_FUNCTION"
STUB_BODY = re.compile(r"^(?:\(void\)\s*\w+\s*;|static_cast<void>\(\s*\w+\s*\)\s*;)*"
                       r"(?:return\s*\(?\s*(?:-?(?:0x[0-9a-fA-F]+|\d+)[uUlL]*|nullptr|true|false|\w*_OK)?\s*\)?\s*;)?$")
SYSTEM_DEPENDENCY = re.compile(r"\b(find_package\s*\((?!\s*(Python3|Threads|Git|LLVM)\b)|pkg_check_modules\b|pkg_search_module\b|find_(library|path|program|file)\b)", re.I)
TITLE = re.compile(r"\b(PPSA|CUSA)\d{5}\b")
EXTENSION = re.compile(r"__attribute__|__declspec|#\s*pragma\b(?!\s+once\b)")
INTEGER = r"(0[xX][0-9a-fA-F']+|0[bB][01']+|[0-9][0-9']*)[uUlLzZ]*"
ALIGNAS = re.compile(rf"\balignas\s*\(\s*(?:{INTEGER}|([A-Za-z_][A-Za-z0-9_]*))\s*\)")
CONSTANT = re.compile(rf"\bconstexpr\b[^;=]*?\b([A-Za-z_][A-Za-z0-9_]*)\s*(?:=\s*|\{{\s*){INTEGER}\s*[;}}]")
NAMESPACE = re.compile(r"\bnamespace\s+((?:[A-Za-z_][A-Za-z0-9_]*\s*::\s*(?:inline\s+)?)*[A-Za-z_][A-Za-z0-9_]*)\s*$|\bnamespace\s*$")
LINKAGE = re.compile(r'\bextern\s*""\s*$')
ALIGNMENT_LIMIT = 8192
HEAP_TABLE = re.compile(rf"\bstd::array\s*<\s*void\s*\*\s*,\s*(?P<array_size>{INTEGER})\s*>\s*(?:const\b\s*)?(?:&&?\s*)?(?P<array_name>\w+)"
                        rf"|\bauto\s+(?P<auto_name>\w+)\s*=\s*std::array\s*<\s*void\s*\*\s*,\s*(?P<auto_size>{INTEGER})\s*>"
                        rf"|\bvoid\s*\*\s*(?:const\s+)?(?P<c_name>\w+)\s*\[\s*(?P<c_size>{INTEGER})?\s*\]")
HEAP_REGISTER = re.compile(r"\bApplicationHeapRegister_nid_no_patch\s*\(\s*(\w+)(?:\s*\.\s*data\s*\(\s*\))?\s*\)")
HEAP_TABLE_ENTRIES = 10
LINK = re.compile(r"\[[^\]]+\]\((<[^<>\r\n]*>|(?!<)[^)\s]+)")
FENCE = re.compile(r"^ {0,3}(`{3,}|~{3,})")
SETEXT = re.compile(r"^ {0,3}(?:=+|-+)[ \t]*$")
BLOCK_START = re.compile(r"^[ \t]*(?:[>#]|[-*+](?:[ \t]|$)|\d{1,9}[.)](?:[ \t]|$)|`{3,}|~{3,})")
LIST_ITEM = re.compile(r"^( {0,3})([-*+]|\d{1,9}[.)])([ \t]+|$)")
NESTED_ITEM = re.compile(r"^( *)([-*+]|\d{1,9}[.)])([ \t]+|$)")
BACKSLASH_ESCAPE = re.compile(r"\\([!-/:-@\[-`{-~])")
BACKTICKS = re.compile(r"`+")
INLINE = re.compile(BACKSLASH_ESCAPE.pattern + r"|`+")
SECTION = re.compile(r"^#{2,3}(?!#)\s*(.+?)\s*$", re.M)
KEY = re.compile(r"^( *)([A-Za-z0-9_-]+|'[^']*'|\"[^\"]*\"):(?:\s+(.*?))?\s*$")
_NON_CODE_TRIGGER = re.compile(r'//[^\n]*|/\*[\s\S]*?\*/|["\']')
_STRING_TAIL = re.compile(r'"(?:\\[\s\S]|[^"\\])*"')
_CHAR_TAIL = re.compile(r"'(?:\\[\s\S]|[^'\\])*'")
_RAW_HEAD = re.compile(r'"(?P<delim>[^\s()\\]{0,16})\(')
_NUM_TAIL = re.compile(r"[A-Za-z0-9_.']*")
_NUMERIC_START = re.compile(r"[0-9]|\.[0-9]")
_ASCII_IDENT = frozenset("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_")
_NUM_PREFIX_CHARS = frozenset("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.'")
_QUOTE_PREFIX_ENDS = frozenset("uULR8")
_NON_NEWLINE = re.compile(r"[^\n]+")



def grep(*args):
    result = subprocess.run(["git", "grep", "--no-color", *args], capture_output=True, encoding="utf-8", errors="replace")
    if result.returncode not in (0, 1):
        result.check_returncode()
    return result.stdout


def git(*args, text=True):
    try:
        result = subprocess.run(
            ["git", "-c", "core.quotePath=false", *args],
            capture_output=True,
            check=True,
        )
    except subprocess.CalledProcessError as error:
        message = error.stderr.decode("utf-8", errors="replace").strip()
        print(
            f"Git command failed: {message or 'unknown Git error'}",
            file=sys.stderr,
        )
        raise SystemExit(2) from None
    except FileNotFoundError:
        print("Git executable not found. Please install Git.", file=sys.stderr)
        raise SystemExit(2) from None

    output = result.stdout
    return output.decode("utf-8", errors="replace") if text else output



class Check:
    def __init__(self, base, head):
        self.head = head
        self.target = base
        self.base = git("merge-base", base, head).strip()
        self.findings = []
        self.added = defaultdict(list)
        self.deletions = defaultdict(list)
        self.status = {}
        self.renamed_from = set()
        self.numstat = {}
        entries = [(metadata.split(), path) for metadata, path in
                   (entry.split("\t", 1) for entry in git("ls-tree", "-rz", "--full-tree", head).split("\0") if entry)]
        self.modes = {path: fields[0] for fields, path in entries}
        self.objects = {path: fields[2] for fields, path in entries if fields[1] == "blob"}
        self.blobs = {}
        self.heading_cache = {}
        self.tree = set(self.modes)
        dirs = {"."} if self.tree else set()
        for path in self.tree:
            slash = path.rfind("/")
            while slash != -1:
                parent = path[:slash] or "/"
                if parent in dirs:
                    break
                dirs.add(parent)
                if slash == 0:
                    break
                slash = parent.rfind("/")
        self.dirs = dirs
        diff = ("--find-renames", "-l0", "--no-relative", "--ignore-submodules=none", self.base, head)
        statuses = iter(git("diff", "--name-status", "-z", *diff).split("\0")[:-1])
        for status in statuses:
            path = next(statuses)
            if status.startswith("R"):
                self.renamed_from.add(path)
                path = next(statuses)
            self.status[path] = status[0]
        statistics = iter(git("diff", "--numstat", "-z", *diff).split("\0")[:-1])
        for line in statistics:
            added, deleted, path = line.split("\t", 2)
            if not path:
                next(statistics)
                path = next(statistics)
            self.numstat[path] = (added, deleted)
        paths = iter([path for path, status in self.status.items() for _ in range(2 if status == "T" else 1)])
        path, number = None, None
        for line in git("diff", "-U0", "--inter-hunk-context=0", "--no-color", "--no-ext-diff", "--no-textconv", "--submodule=short", *diff).split("\n"):
            if line.startswith("diff --git "):
                path, number = next(paths), None
            elif line.startswith("@@"):
                start, count = re.search(r"\+(\d+)(?:,(\d+))?", line).groups()
                number = int(start)
                if path and count == "0":
                    self.deletions[path].append(number)
            elif path and number is not None and line.startswith("+"):
                self.added[path].append((number, line[1:]))
                number += 1
        needs_debt = any(
            (path.startswith("core/libs/prx/") and os.path.splitext(path)[1] in CPP)
            or is_debt(path) or is_debt_fragment(path)
            for path in self.status
        )
        debt_paths = [path for path in sorted(self.tree) if is_debt(path) or is_debt_fragment(path)] if needs_debt else []
        self.read(debt_paths +
                  [path for path, (added, _) in self.numstat.items() if self.status.get(path) != "D" and added != "-" and
                   not path.startswith("3rdparty/") and os.path.splitext(path)[1].lower() not in IMAGES])

    def changes_debt(self):
        return any(is_debt(path) or is_debt_fragment(path) for path in self.status)

    def report(self, rule, path, line, detail=""):
        self.findings.append((rule, path, line, detail))

    def files(self, predicate):
        return [(path, lines) for path, lines in self.added.items() if not path.startswith("3rdparty/") and predicate(PurePosixPath(path))]

    def read(self, paths):
        pending = [path for path in dict.fromkeys(paths) if path in self.objects and path not in self.blobs]
        if not pending:
            return
        data = subprocess.run(["git", "cat-file", "--batch"], input="".join(f"{self.objects[path]}\n" for path in pending).encode(),
                              capture_output=True, check=True).stdout
        offset = 0
        for path in pending:
            end = data.index(b"\n", offset)
            header = data[offset:end].split()
            offset = end + 1
            if len(header) == 3 and header[1] == b"blob":
                size = int(header[2])
                self.blobs[path] = data[offset:offset + size]
                offset += size + 1

    def blob(self, path):
        data = self.blobs.get(path)
        return git("show", f"{self.head}:{path}", text=False) if data is None else data

    def show(self, path):
        return self.blob(path).decode("utf-8", errors="replace")

    def anchors(self, path):
        if path not in self.heading_cache:
            self.heading_cache[path] = heading_anchors(self.show(path))
        return self.heading_cache[path]

    def code(self):
        debt = None
        exports = {}
        unknowns, symbols, aliases = [], [], []
        for path, lines in self.files(lambda p: p.suffix in CPP):
            core = path.startswith("core/") and "/tests/" not in f"/{path}/"
            raw = self.show(path)
            source = raw.split("\n")
            stripped = cpp_text(raw)
            expanded = expand_abi_aliases(stripped).split("\n")
            plain = stripped.split("\n")
            masked = cpp_text(raw, preserve_comments=True).split("\n")
            assembly = asm_exports(raw) if core and path.startswith("core/libs/prx/") else {}
            constants, starts = None, None
            for number, text in lines:
                bare = masked[number - 1]
                if ("//" in bare or "/*" in bare) and not ALLOWED_COMMENT.match(bare) and not license_run(source, expanded, number - 1):
                    self.report("comment", path, number)
                ext = EXTENSION.search(plain[number - 1])
                if ext:
                    self.report("extension", path, number, ext.group(0))
                if "alignas" in bare:
                    if constants is None:
                        constants = named_constants(stripped)
                        starts = list(itertools.accumulate((len(line) + 1 for line in masked), initial=0))
                    alignment = over_aligned(bare, constants, starts[number - 1])
                    if alignment:
                        self.report("alignment", path, number, alignment)
                if core:
                    title = TITLE.search(text)
                    if title:
                        self.report("title-specific", path, number, title.group(0))
                bare = expanded[number - 1]
                if core and path.startswith("core/libs/prx/"):
                    unknowns.extend((nid, name, path, number) for nid, name in source_aliases(text) if "unknown" in name.lower())
                    aliases.extend((nid, name, path, number) for nid, name in source_aliases(text))
                    symbols.extend((symbol, path, number) for symbol in nid_symbols(text))
                exports.update((name, (path, number)) for name in assembly.get(number, ()) if not name.endswith(("_nid_no_patch", "_nid_no_patch_cut")))
                match = EXPORT.search(bare)
                if match and core and path.startswith("core/libs/prx/") and not match.group(1).endswith(("_nid_no_patch", "_nid_no_patch_cut")):
                    source = source or self.show(path).splitlines()
                    body = function_body(source, number - 1)
                    if body is None:
                        continue
                    exports[match.group(1)] = (path, number)
                    if match.group(1).startswith("sce") and STUB_BODY.match(body):
                        if debt is None:
                            debt = self.stub_debt()
                        if not listed(debt, match.group(1), path):
                            self.report("silent-stub", path, number, match.group(1))
        self.heap_tables()
        self.touched_stubs(debt)
        self.duplicates(exports)
        self.duplicate_nids(exports, aliases)
        self.unknown_nids(unknowns, symbols)
        for path, lines in self.files(lambda p: p.suffix in (".py", ".cmake") or p.name == "CMakeLists.txt"):
            source = self.show(path)
            comments = python_comments(source) if path.endswith(".py") else cmake_comments(source)
            for number, text in lines:
                shebang = number == 1 and text.removeprefix("\ufeff").startswith("#!")
                comment = number in comments if comments is not None else "#" in STRINGS.sub('""', text)
                if comment and not shebang:
                    self.report("comment", path, number)
        if self.changes_debt():
            self.findings = [finding for finding in self.findings if finding[0] != "comment"]

    def heap_tables(self):
        for path in sorted(set(self.added) | set(self.deletions)):
            if PurePosixPath(path).suffix not in CPP or path.startswith("3rdparty/") or path not in self.tree:
                continue
            stripped = cpp_text(self.show(path))
            if "ApplicationHeapRegister_nid_no_patch" not in stripped:
                continue
            added = {number for number, _ in self.added.get(path, ())}
            deleted = self.deletions.get(path, ())
            for first, last, table in short_heap_tables(stripped):
                if added.intersection(range(first, last + 1)) or any(first <= number < last for number in deleted):
                    self.report("heap-table", path, first, table)

    def touched_stubs(self, debt):
        seen = {(path, line) for rule, path, line, _ in self.findings if rule == "silent-stub"}
        for path in sorted(set(self.added) | set(self.deletions)):
            if PurePosixPath(path).suffix not in CPP or not path.startswith("core/libs/prx/") or "tests" in PurePosixPath(path).parts or path not in self.tree:
                continue
            source = self.show(path).split("\n")
            expanded = expand_abi_aliases(cpp_text("\n".join(source))).split("\n")
            starts = [index for index, bare in enumerate(expanded) if EXPORT.search(bare)]
            ranges = [(number - 1, number - 1) for number, _ in self.added.get(path, ())]
            ranges += [(number - 1, number) for number in self.deletions.get(path, ()) if number > 0]
            spans = {}
            for first, last in ranges:
                position = bisect.bisect_right(starts, first) - 1
                if position < 0:
                    continue
                start = starts[position]
                if start not in spans:
                    spans[start] = function_span(source, start)
                if spans[start] is None or last > spans[start][1]:
                    continue
                name = EXPORT.search(expanded[start]).group(1)
                if (path, start + 1) in seen or not name.startswith("sce") or name.endswith(("_nid_no_patch", "_nid_no_patch_cut")):
                    continue
                seen.add((path, start + 1))
                if not STUB_BODY.match(spans[start][0]):
                    continue
                if debt is None:
                    debt = self.stub_debt()
                if not listed(debt, name, path):
                    self.report("silent-stub", path, start + 1, name)

    def stub_debt(self):
        texts = {path: self.show(path) for path in sorted(self.tree) if is_debt(path)}
        fragments = [path for path in sorted(self.tree) if is_debt_fragment(path)]
        if fragments:
            import debt_fold
            try:
                folded = debt_fold.fold_blobs({path: self.blob(path) for path in list(texts) + fragments})
            except debt_fold.FoldError:
                folded = {}
            texts.update({debt_fold.debt_file(library): text for library, text in folded.items()})
        return [entry for path, text in texts.items() for entry in silent_stub_debt(text, path)]

    def duplicates(self, exports):
        if not exports:
            return
        paths = sorted(path for path in self.objects if path.startswith("core/libs/prx/") and
                       "/tests/" not in f"/{path}/")
        self.read(paths)
        export_names = tuple(exports)
        use_substring = len(export_names) <= 32
        for path in paths:
            text = self.show(path)
            if "APS5_VABI" not in text and "ASM_FUNCTION" not in text:
                continue
            if use_substring:
                if not any(name in text for name in export_names):
                    continue
            elif exports.keys().isdisjoint(re.findall(r"\w+", text)):
                continue
            source = expand_abi_aliases(cpp_text(text)).split("\n")
            assembly = asm_exports(text)
            for number, line in enumerate(source):
                names = [match.group(1) for match in EXPORT.finditer(line)
                         if match.group(1) in exports and library(path) != library(exports[match.group(1)][0])
                         and function_body(source, number) is not None]
                names += [name for name in assembly.get(number + 1, ()) if name in exports and library(path) != library(exports[name][0])]
                for name in names:
                    own, own_number = exports[name]
                    self.report("duplicate-export", own, own_number, f"{name} is also in {library(path)}")

    def duplicate_nids(self, exports, aliases):
        if not exports and not aliases:
            return
        paths = sorted(path for path in self.objects if path.startswith("core/libs/prx/") and
                       "/tests/" not in f"/{path}/")
        self.read(paths)
        tree_symbols, tree_aliases = defaultdict(list), defaultdict(list)
        for path in paths:
            if PurePosixPath(path).suffix not in CPP:
                continue
            text = self.show(path)
            if "APS5_VABI" not in text and "ASM_FUNCTION" not in text and "APS5_EXPORT" not in text:
                continue
            lib = library(path)
            raw = text.split("\n")
            source = expand_abi_aliases(cpp_text(text)).split("\n")
            assembly = asm_exports(text)
            for number, line in enumerate(source):
                names = [(match.group(1), False) for match in EXPORT.finditer(line)]
                names += [(name, True) for name in assembly.get(number + 1, ())]
                for name, is_assembly in names:
                    if name.endswith(("_nid_no_patch", "_nid_no_patch_cut")):
                        continue
                    if not is_assembly and function_body(source, number) is None:
                        continue
                    nid = symbol_nid(name)
                    if nid:
                        tree_symbols[(lib, nid)].append((name, path, number + 1))
            for number, line in enumerate(raw):
                for nid, name in source_aliases(line):
                    tree_aliases[(lib, nid)].append((name, path, number + 1))
        reported = set()

        def report(path, number, nid, name, other, other_path, other_number):
            key = (library(path), nid, tuple(sorted((name, other))))
            if key in reported:
                return
            reported.add(key)
            self.report("duplicate-nid", path, number, f"{nid} is also the NID of {other} at {other_path}:{other_number}")

        for name, (path, number) in exports.items():
            nid = symbol_nid(name)
            if not nid:
                continue
            lib = library(path)
            for other, other_path, other_number in tree_aliases.get((lib, nid), ()):
                report(path, number, nid, name, other, other_path, other_number)
        for nid, name, path, number in aliases:
            lib = library(path)
            for other, other_path, other_number in tree_symbols.get((lib, nid), ()):
                report(path, number, nid, name, other, other_path, other_number)
            for other, other_path, other_number in tree_aliases.get((lib, nid), ()):
                if other != name:
                    report(path, number, nid, name, other, other_path, other_number)

    def unknown_nids(self, unknowns, symbols):
        if not unknowns and not symbols:
            return
        output = grep("-InE", "--full-name", NID_SOURCES, self.head, "--", ":(top)core/libs/prx")
        tree_unknowns, tree_symbols = defaultdict(list), defaultdict(list)
        need_symbols = bool(unknowns)
        for line in output.split("\n"):
            if not line:
                continue
            if not need_symbols and "unknown" not in line.lower():
                continue
            path, number, text = line.split(":", 3)[1:]
            if "/tests/" in f"/{path}/" or os.path.splitext(path)[1] not in CPP:
                continue
            if "unknown" in text.lower():
                for nid, name in source_aliases(text):
                    if "unknown" in name.lower():
                        tree_unknowns[nid].append(f"{name} at {path}:{number}")
            if need_symbols:
                for symbol in nid_symbols(text):
                    tree_symbols[symbol_nid(symbol)].append(f"{symbol} at {path}:{number}")
        for nid, name, path, number in unknowns:
            if tree_symbols[nid]:
                self.report("unknown-nid", path, number, f"{nid} ({name}) is {tree_symbols[nid][0]}")
        for symbol, path, number in symbols:
            nid = symbol_nid(symbol)
            if tree_unknowns[nid]:
                self.report("unknown-nid", path, number, f"{symbol} has the NID {nid} of {tree_unknowns[nid][0]}")

    def build(self):
        for path, lines in self.files(lambda p: p.name == "CMakeLists.txt" or p.suffix == ".cmake"):
            if path == "cmake/SystemDeps.cmake":
                continue
            code = cmake_code(self.show(path)).split("\n")
            for number, text in lines:
                if SYSTEM_DEPENDENCY.search(code[number - 1] if 0 < number <= len(code) else text.split("#", 1)[0]):
                    self.report("system-dependency", path, number, text.strip())
        for number, text in self.added.get(".gitmodules", []):
            match = re.match(r"\s*path\s*=\s*(\S+)", text)
            if match and not match.group(1).startswith("3rdparty/"):
                self.report("system-dependency", ".gitmodules", number, match.group(1))

    def shaders(self):
        if self.changes_debt():
            return
        for path, lines in self.files(lambda p: p.suffix in (".comp", ".frag", ".vert", ".glsl")):
            masked = cpp_text(self.show(path), preserve_comments=True).split("\n")
            for number, _ in lines:
                bare = masked[number - 1]
                if ("//" in bare or "/*" in bare) and not ALLOWED_COMMENT.match(bare):
                    self.report("comment", path, number)

    def assembly(self):
        if self.changes_debt():
            return
        for path, lines in self.files(lambda p: p.suffix in ASSEMBLY):
            preprocessed = PurePosixPath(path).suffix == ".S"
            raw = self.show(path)
            source = raw.split("\n")
            expanded = cpp_text(raw).split("\n")
            masked = cpp_text(raw, preserve_comments=True).split("\n")
            directives = set()
            for number, text in enumerate(masked, 1):
                if preprocessed and (DIRECTIVE.match(text) or (number - 1 in directives and masked[number - 2].rstrip().endswith("\\"))):
                    directives.add(number)
            for number, _ in lines:
                bare = masked[number - 1]
                comment = "//" in bare or "/*" in bare or ("#" in bare and number not in directives)
                if comment and not (preprocessed and ALLOWED_COMMENT.match(bare)) and not license_run(source, expanded, number - 1):
                    self.report("comment", path, number)

    def submodules(self):
        result = subprocess.run(["git", "config", "--no-includes", "-z", "--blob", f"{self.head}:.gitmodules", "--list"],
                                capture_output=True, encoding="utf-8", errors="replace")
        values = {key: value for key, _, value in (entry.partition("\n") for entry in result.stdout.split("\0") if entry)}
        return {path for key, path in values.items() if key.endswith(".path") and values.get(f"{key[:-5]}.url")}

    def repository(self):
        gitlinks = {path for path, mode in self.modes.items() if mode == "160000" and path.startswith("3rdparty/")}
        checked = gitlinks if ".gitmodules" in self.status else gitlinks & self.status.keys()
        if checked:
            for path in sorted(checked - self.submodules()):
                self.report("system-dependency", path, 0, "submodule without a url in .gitmodules")
        for path, (added, deleted) in self.numstat.items():
            if path.startswith("3rdparty/"):
                continue
            if self.modes.get(path) == "160000":
                self.report("system-dependency", path, 0, "submodule outside 3rdparty/")
                continue
            suffix = PurePosixPath(path).suffix.lower()
            if self.status.get(path) != "D" and (added == "-" or suffix in IMAGES or not utf8(self.blob(path))):
                self.report("binary", path, 0)
            if self.status.get(path) in ("A", "R") and allowed_notes(path) is False:
                self.report("notes-file", path, 0)

    def docs(self):
        files = dict(self.files(lambda p: p.suffix == ".md"))
        for path, status in self.status.items():
            if status == "R" and not path.startswith("3rdparty/") and PurePosixPath(path).suffix == ".md":
                files[path] = list(enumerate(self.show(path).split("\n"), 1))
        for path, lines in files.items():
            source = self.show(path)
            code = code_lines(source)
            entries = debt_entries(source) if is_debt(path) else {}
            bases = link_bases(path, source)
            for number, text in lines:
                if is_debt(path) and text.startswith("- "):
                    name = debt_name(entries.get(number, text))
                    expected = f"{DEBT_DIR}{name}.md" if name else DEBT
                    if path != expected:
                        self.report("debt-file", path, number, expected)
                if number in code:
                    continue
                for target, resolved in links(bases[number], text):
                    if resolved not in self.tree and resolved not in self.dirs:
                        self.report("doc-link", path, number, target)
                for target, resolved, fragment in fragment_links(bases[number], text):
                    if resolved.endswith(".md") and resolved in self.tree and fragment not in self.anchors(resolved):
                        self.report("doc-anchor", path, number, target)
        deleted = {path for path, status in self.status.items() if status == "D"} | self.renamed_from
        deleted |= {str(parent) for path in deleted for parent in PurePosixPath(path).parents}
        if deleted:
            for path in sorted(self.tree):
                if path.startswith("3rdparty/") or PurePosixPath(path).suffix != ".md" or path in deleted:
                    continue
                checked = {number for number, _ in files.get(path, [])}
                source = self.show(path)
                code = code_lines(source)
                bases = link_bases(path, source)
                for number, text in enumerate(source.split("\n"), 1):
                    if number in checked or number in code:
                        continue
                    for target, resolved in links(bases[number], text):
                        if resolved in deleted and resolved not in self.tree and resolved not in self.dirs:
                            self.report("doc-link", path, number, target)
        removed = {}
        if getattr(self, "base", None):
            for path, status in self.status.items():
                if status != "M" or path.startswith("3rdparty/") or PurePosixPath(path).suffix != ".md":
                    continue
                lost = heading_anchors(git("show", f"{self.base}:{path}")) - self.anchors(path)
                if lost:
                    removed[path] = lost
        if removed:
            self.read([path for path in self.tree if PurePosixPath(path).suffix == ".md" and not path.startswith("3rdparty/")])
            for path in sorted(self.tree):
                if path.startswith("3rdparty/") or PurePosixPath(path).suffix != ".md" or path in deleted:
                    continue
                checked = {number for number, _ in files.get(path, [])}
                source = self.show(path)
                code = code_lines(source)
                bases = link_bases(path, source)
                for number, text in enumerate(source.split("\n"), 1):
                    if number in checked or number in code:
                        continue
                    for target, resolved, fragment in fragment_links(bases[number], text):
                        if fragment in removed.get(resolved, ()):
                            self.report("doc-anchor", path, number, target)

    def debt_entries(self):
        known = {label for labels in DEBT_LABELS.values() for label in labels}
        for path, lines in self.files(lambda p: is_debt(p.as_posix())):
            entry_lines = {start + offset for start, entry in debt_entries(self.show(path)).items() for offset in range(len(entry.split("\n")))}
            for number, text in lines:
                text = text.removesuffix("\r")
                if long_debt_entry(text):
                    self.report("debt-length", path, number, f"{len(text)} characters")
                for label in debt_labels(text) if number in entry_lines else []:
                    if label not in known:
                        self.report("debt-labels", path, number, label)

    def target_debt(self):
        entries = [(metadata.split(), path) for metadata, path in
                   (entry.split("\t", 1) for entry in git("ls-tree", "-rz", "--full-tree", self.target, "--", DEBT, DEBT_DIR).split("\0") if entry)]
        objects = {path: fields[2] for fields, path in entries if fields[1] == "blob" and (is_debt(path) or is_debt_fragment(path))}
        names = sorted(objects)
        data = subprocess.run(["git", "cat-file", "--batch"], input="".join(f"{objects[path]}\n" for path in names).encode(),
                              capture_output=True, check=True).stdout
        blobs, offset = {}, 0
        for path in names:
            end = data.index(b"\n", offset)
            size = int(data[offset:end].split()[2])
            blobs[path] = data[end + 1:end + 1 + size]
            offset = end + 2 + size
        return blobs

    def merged_with_target(self, path, ours):
        theirs = self.blob(path)
        if ours is None:
            return theirs
        ancestor = git("cat-file", "blob", f"{self.base}:{path}", text=False) if self.status[path] == "M" else b""
        if ancestor == ours:
            return theirs
        union = ["--union"] if is_debt(path) and path != DEBT else []
        with tempfile.TemporaryDirectory() as directory:
            files = [Path(directory, name) for name in ("ours", "ancestor", "theirs")]
            for file, data in zip(files, (ours, ancestor, theirs)):
                file.write_bytes(data)
            result = subprocess.run(["git", "-c", "merge.conflictStyle=merge", "merge-file", "-p", *union, *files], capture_output=True)
        return theirs if result.returncode else result.stdout

    def debt_fragments(self):
        import debt_fold
        changed = {path for path, status in self.status.items() if status != "D" and is_debt_fragment(path)}
        if not changed and not any(is_debt(path) for path in self.status):
            return
        known = {label for labels in DEBT_LABELS.values() for label in labels}
        target = self.target_debt()
        merged = dict(target)
        for path in self.renamed_from:
            merged.pop(path, None)
        for path, status in self.status.items():
            if is_debt(path) or is_debt_fragment(path):
                if status == "D":
                    merged.pop(path, None)
                else:
                    merged[path] = self.merged_with_target(path, target.get(path))

        def problems(files):
            try:
                debt_fold.fold_blobs(files)
            except debt_fold.FoldError as error:
                return str(error).split("\n")
            return []

        already = set(problems(target))
        for problem in problems(merged):
            found = [(path, int(line)) for path, line in re.findall(r"(\S+\.md):(\d+)", problem)]
            ours = [place for place in found if place[0] in changed]
            if ours:
                self.report("debt-fragment", ours[0][0], ours[0][1], problem)
            elif found and problem not in already:
                self.report("debt-fragment", found[0][0], found[0][1], problem)
        for path in sorted(changed):
            try:
                operations = debt_fold.parse_fragment(merged, path)
            except debt_fold.FoldError:
                continue
            for operation in operations:
                for entry in debt_fold.units(operation.body).values():
                    if not entry.startswith("- "):
                        continue
                    name = debt_name(entry)
                    expected = f"{DEBT_DIR}{name}.md" if name else DEBT
                    if expected != debt_fold.debt_file(operation.library):
                        self.report("debt-file", path, operation.line, expected)
                    first = entry.split("\n")[0]
                    if long_debt_entry(first):
                        self.report("debt-length", path, operation.line, f"{len(first)} characters")
                    for label in debt_labels(entry):
                        if label not in known:
                            self.report("debt-labels", path, operation.line, label)
        try:
            findings = debt_fold.stale(git("rev-parse", "--show-toplevel").strip(), self.target, self.head)
        except debt_fold.HistoryError as error:
            print(f"did not check for stale debt fragments: {error}", file=sys.stderr)
            return
        for operation, file, fragment, commit in findings:
            self.report("debt-stale", operation.fragment, operation.line, debt_fold.stale_detail(operation, file, fragment, commit))

    def workflows(self):
        for path in sorted(self.status):
            if self.status[path] == "D" or not re.fullmatch(r"\.github/workflows/[^/]+\.ya?ml", path):
                continue
            source = self.show(path).splitlines()
            lines = [(number, KEY.match(re.sub(r"(^|\s)#.*", "", text))) for number, text in enumerate(source, 1)]
            lines = [(number, len(match[1]), match[2].strip("'\""), match[3] or "") for number, match in lines if match]
            triggers = [entry for entry in lines if entry[1] == 0 and entry[2] == "on"]
            if not triggers or pull_request_filtered(lines, triggers[0], source):
                continue
            for number, name, needs, condition in jobs(lines, source):
                if name != "eligibility" and ("eligibility" not in needs or "needs.eligibility.outputs." not in condition):
                    self.report("ci-gate", path, number, name)

    def commits(self):
        for line in filter(None, git("log", "--no-merges", "--format=%H %h %s", f"{self.base}..{self.head}").split("\n")):
            commit, short, subject = line.split(" ", 2)
            if CONVENTIONAL.match(subject):
                continue
            headers = git("cat-file", "commit", commit, text=False).partition(b"\n\n")[0]
            if sum(line.startswith(b"parent ") for line in headers.splitlines()) < 2:
                self.report("commit-subject", "", 0, f"{short} {subject}")

    def environment_source_paths(self, ref, tokens, extensions=CPP):
        patterns = [arg for token in tokens for arg in ("-e", token)]
        output = grep("--full-name", "-F", "-l", "-z", *patterns, ref, "--", ":(top)core", ":(top)tools", ":(top,exclude)tools/tests")
        paths = {entry.partition(":")[2] for entry in output.split("\0") if entry}
        return {path for path in paths if PurePosixPath(path).suffix in extensions}

    def switch_literals(self, paths, load):
        reads = {}
        for path in sorted(paths):
            text = env_reference.cpp_reads(load(path))
            for reader, match in env_reference.line_reads(text):
                if reader == "SwitchOn":
                    reads.setdefault(match.group("name"), (path, text.count("\n", 0, match.start()) + 1))
        return reads

    def multiline_getenv_reads(self, source):
        text = env_reference.cpp_reads(source)
        reads = []
        for reader, match in env_reference.line_reads(text):
            call = text[match.start():match.end()]
            if reader == "getenv" and "\n" in call:
                reads.append((re.sub(r"\s+", "", call), match.group("name"), text.count("\n", 0, match.start()) + 1))
        return reads

    def env_reference(self):
        doc = "docs/dev/ENVIRONMENT.md"
        added, removed = {}, set()
        path, number, in_hunk = "", 0, False
        for line in git("diff", "-U0", "--inter-hunk-context=0", "--no-color", "--no-ext-diff", "--no-textconv", "--no-relative",
                        "--find-renames", "--dst-prefix=b/", self.base, self.head, "--", ":(top)core", ":(top)tools", ":(top,exclude)tools/tests", f":(top){doc}").split("\n"):
            if line.startswith("diff --git"):
                path, in_hunk = "", False
            elif line.startswith("@@"):
                number = int(re.search(r"\+(\d+)", line).group(1)) - 1
                in_hunk = True
            elif in_hunk and path != doc:
                if line.startswith("+") and PurePosixPath(path).suffix != ".py":
                    number += 1
                    for reader, match in env_reference.line_reads(line[1:]):
                        if reader != "SwitchOn":
                            added.setdefault(match.group("name"), (path, number))
                elif line.startswith("-") and PurePosixPath(path).suffix != ".py":
                    removed.update(match.group("name") for reader, match in env_reference.line_reads(line[1:])
                                   if reader != "SwitchOn")
            elif line.startswith("+++ b/"):
                path = line[6:].removesuffix("\t")
        base_has_doc = git("ls-tree", "--full-tree", "--name-only", self.base, "--", doc).strip() == doc
        base_documented = set(env_reference.documented_names(git("show", f"{self.base}:{doc}"))) if base_has_doc else set()
        documented = set(env_reference.documented_names(self.show(doc))) if doc in self.tree else set()
        dropped = base_documented - documented
        changed_cpp = {path for path in self.status.keys() | self.renamed_from
                       if path.startswith("core/") and PurePosixPath(path).suffix in ENV_CPP}
        changed_python = {path for path in self.status.keys() | self.renamed_from
                          if (path.startswith("core/") or (path.startswith("tools/") and not path.startswith("tools/tests/")))
                          and PurePosixPath(path).suffix == ".py"}
        if changed_cpp or changed_python:
            base_paths = set(git("ls-tree", "-r", "--full-tree", "--name-only", self.base).splitlines())
            for source in sorted(changed_python):
                old_reads = (env_reference.reads_from_sources([(PurePosixPath(source), git("show", f"{self.base}:{source}"))])
                             if source in base_paths else {})
                new_reads = (env_reference.reads_from_sources([(PurePosixPath(source), self.show(source))])
                             if source in self.tree else {})
                for name, sites in new_reads.items():
                    if name not in old_reads and sites:
                        added.setdefault(name, (source, sites[0][1]))
                removed.update(old_reads.keys() - new_reads.keys())
            for source in sorted(changed_cpp):
                old_reads = self.multiline_getenv_reads(git("show", f"{self.base}:{source}")) if source in base_paths else []
                new_reads = self.multiline_getenv_reads(self.show(source)) if source in self.objects else []
                old_counts = Counter(signature for signature, _, _ in old_reads)
                old_names = {signature: name for signature, name, _ in old_reads}
                for signature, name, line in new_reads:
                    if old_counts[signature]:
                        old_counts[signature] -= 1
                    else:
                        added.setdefault(name, (source, line))
                removed.update(old_names[signature] for signature, count in old_counts.items() if count)
        changed_core = {path for path in self.status.keys() | self.renamed_from
                        if path.startswith("core/") and PurePosixPath(path).suffix in ENV_CPP}
        head_switches = self.environment_source_paths(self.head, ("SwitchOn",), ENV_CPP) if changed_core or dropped else set()
        base_switches = self.environment_source_paths(self.base, ("SwitchOn",), ENV_CPP) if changed_core else set()
        previous = self.switch_literals(base_switches & changed_core, lambda path: git("show", f"{self.base}:{path}"))
        current = self.switch_literals(head_switches & changed_core, self.show)
        removed_switches = previous.keys() - current.keys()
        removed.update(removed_switches)
        for name in current.keys() - previous.keys():
            added.setdefault(name, current[name])
        if not added and not removed and not dropped:
            return
        reads = set()
        need_reads = sorted(removed | dropped)
        verify_in_source = removed | dropped
        if need_reads:
            patterns = [arg for name in need_reads for arg in ("-e", name)] if len(need_reads) <= 64 else ["-e", "APS5_", "-e", "ANYPS5_"]
            output = grep("-nF", "--full-name", *patterns, self.head, "--", ":(top)core", ":(top)tools", ":(top,exclude)tools/tests")
            for line in output.split("\n"):
                reads.update(match.group("name") for reader, match in env_reference.line_reads(line)
                             if reader != "SwitchOn" and match.group("name") not in verify_in_source)
        missing = verify_in_source - reads
        if missing:
            tokens = sorted(missing) if len(missing) <= 64 else env_reference.PREFIXES
            paths = self.environment_source_paths(self.head, tokens, ENV_CPP | {".py"})
            self.read(paths)
            for source in paths:
                if PurePosixPath(source).suffix == ".py":
                    reads.update(env_reference.reads_from_sources([(PurePosixPath(source), self.show(source))]))
                else:
                    text = env_reference.cpp_reads(self.show(source))
                    reads.update(match.group("name") for _, match in env_reference.line_reads(text))
        if set(need_reads) - reads:
            readers = self.environment_source_paths(self.head, env_reference.IDENTIFIER_READERS, ENV_CPP)
            candidates = [PurePosixPath(path) for path in self.objects if path.startswith("core/") and PurePosixPath(path).suffix in ENV_CPP]
            reads.update(env_reference.reads_with_includes(
                map(PurePosixPath, readers), candidates, lambda path: self.show(path.as_posix())))
        if git("ls-tree", "--full-tree", "--name-only", self.target, "--", doc).strip() == doc:
            documented |= set(env_reference.documented_names(git("show", f"{self.target}:{doc}"))) - dropped
        for name, (source, line) in sorted(added.items()):
            if name not in documented:
                self.report("env-reference", source, line, f"{name} is read here but has no row in {doc}")
        for name in sorted(removed - reads):
            if name in documented:
                self.report("env-reference", doc, 0, f"{name} has a row but the code no longer reads it")
        for name in sorted(dropped & reads - documented):
            self.report("env-reference", doc, 0, f"{name} is still read by the code but this pull request removes its row")

    def pull_request(self, title, body, check_title=True, check_body=True):
        if check_title and not CONVENTIONAL.match(title):
            self.report("pr-title", "", 0, title)
        if not check_body:
            return
        body = re.sub(r"<!--.*?-->", "", (body or "").lstrip("\ufeff"), flags=re.S)
        sections = dict(zip(SECTION.findall(body), SECTION.split(body)[2::2]))
        for name in ("What", "Tested", "Checklist"):
            if name not in sections:
                found = re.search(rf"^[ \t]*#+[ \t]*{name}[ \t]*$", body, re.M | re.I)
                hint = f"; found '{found.group(0).strip()}'" if found else ""
                self.report("pr-template", "", 0, f"add the '### {name}' heading of the template{hint}")
            elif not sections[name].strip():
                self.report("pr-template", "", 0, f"fill the '### {name}' section")
        checklist = sections.get("Checklist", "")
        for item in re.findall(r"^\s*[-*+]\s*\[ \]\s*(.+)$", checklist, re.M):
            self.report("pr-template", "", 0, f"unchecked: {item.strip()}")
        if checklist and not re.search(r"AI-assisted:[ \t]*(yes|no)\b", checklist, re.I):
            self.report("pr-template", "", 0, "answer AI-assisted with yes or no")
        if checklist and not re.search(r"Depends on:(?:[ \t]*|\s*[-*+][ \t]+)(#\d+|none)\b", checklist, re.I):
            self.report("pr-template", "", 0, "fill Depends on with #N or none")


def utf8(data):
    try:
        data.decode("utf-8")
    except UnicodeDecodeError:
        return False
    return True


def fenced_lines(text):
    inside = set()
    fence = None
    for number, line in enumerate(text.split("\n"), 1):
        if fence is None:
            match = FENCE.match(line)
            if match and (match.group(1)[0] == "~" or "`" not in line[match.end():]):
                fence = match.group(1)
                inside.add(number)
        else:
            inside.add(number)
            if re.fullmatch(r" {0,3}" + re.escape(fence[0]) + "{" + str(len(fence)) + r",}[ \t]*\r?", line):
                fence = None
    return inside


def indented_code_lines(text):
    inside = set()
    content, previous_blank, block = None, True, False
    for number, line in enumerate(text.split("\n"), 1):
        expanded = line.expandtabs(4)
        indent = len(expanded) - len(expanded.lstrip(" "))
        item = LIST_ITEM.match(expanded)
        if item is None and content is not None and content <= indent <= content + 3:
            item = NESTED_ITEM.match(expanded)
        if item:
            content = indent + len(item.group(2)) + max(1, len(item.group(3).expandtabs(4)))
            block = False
        elif indent >= (4 if content is None else content + 4) and (block or previous_blank):
            inside.add(number)
            block = True
        else:
            block = False
            if expanded.strip() and content is not None and indent < content:
                content = None
        previous_blank = not expanded.strip()
    return inside


def code_lines(text):
    return fenced_lines(text) | indented_code_lines(text)


def setext_title(line):
    stripped = line.removesuffix("\r")
    if not stripped.strip() or len(stripped) - len(stripped.lstrip(" ")) > 3:
        return None
    if BLOCK_START.match(stripped) or HEADING.match(stripped) or SETEXT.match(stripped):
        return None
    title = stripped.strip()
    return title if any(ch.isalnum() for ch in title) else None


def link_syntax(text):
    def blank(value):
        return re.sub(r"[^\r\n]", " ", value)

    lines = text.split("\n")
    for number in fenced_lines(text):
        lines[number - 1] = re.sub(r"[^\r]", " ", lines[number - 1])
    text = "\n".join(lines)
    parts = []
    cursor = 0
    while match := INLINE.search(text, cursor):
        parts.append(text[cursor:match.start()])
        token = match[0]
        end = match.end()
        if token.startswith("\\"):
            parts.append("\0" * len(token))
        else:
            close = next((tick for tick in BACKTICKS.finditer(text, end) if tick[0] == token), None)
            if close:
                end = close.end()
                parts.append(blank(text[match.start():end]))
            else:
                parts.append(token)
        cursor = end
    parts.append(text[cursor:])
    return "".join(parts)


def links(path, text):
    result = []
    for match in LINK.finditer(link_syntax(text)):
        target = text[match.start(1):match.end(1)]
        if target.startswith("<"):
            target = target[1:-1]
        target = BACKSLASH_ESCAPE.sub(r"\1", target)
        if not target or re.match(r"[A-Za-z][A-Za-z0-9+.-]*:|//|#", target):
            continue
        target = target.split("#", 1)[0].split("?", 1)[0]
        decoded = unquote(target)
        result.append((target, posixpath.normpath(decoded.lstrip("/") if decoded.startswith("/") else str(PurePosixPath(path).parent / decoded))))
    return result


HEADING = re.compile(r"^ {0,3}(#{1,6})[ \t]+(.*?)(?:[ \t]+#+)?[ \t]*$")
MARKDOWN_LINK = re.compile(r"\[((?:[^\[\]]|\[[^\[\]]*\](?!\())*)\]\([^)]*\)")
HEADING_LITERAL = re.compile(r"(?<=\]\()(?P<destination>[ \t]*(?:<[^<>\r\n]*>|(?:\\.|[^\s()\\]|\([^()]*\))+)"
                             r"""(?:[ \t]+(?:"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|\((?:\\.|[^()\\])*\)))?)(?=[ \t]*\))"""
                             r"|\\(?P<escaped>[!-/:-@\[-`{-~])|(?P<ticks>`+)(?!`)(?P<code>.+?)(?<!`)(?P=ticks)(?!`)|(?P<unpaired>`+)"
                             r"|<(?P<autolink>[A-Za-z][A-Za-z0-9+.-]+:[^\s<>]*|[^\s<>@]+@[^\s<>]+)>"
                             r"|(?P<tag></[A-Za-z][A-Za-z0-9-]*\s*>|<[A-Za-z][A-Za-z0-9-]*"
                             r"(?:\s+[A-Za-z_:][A-Za-z0-9_.:-]*(?:\s*=\s*(?:[^\s\"'=<>`]+|'[^']*'|\"[^\"]*\"))?)*\s*/?>)"
                             r"|(?P<marker>[\ue000\ue001])|(?P<entity>&(?:#\d{1,7}|#[xX][0-9A-Fa-f]{1,6}|[A-Za-z][A-Za-z0-9]*);)")


@functools.lru_cache(maxsize=1)
def label_ends(text):
    depth, ends = 0, set()
    for match in re.finditer(r"\\.|[\[\]]", text):
        if match[0] == "[":
            depth += 1
        elif match[0] == "]" and depth:
            depth -= 1
            ends.add(match.start())
    return ends


def drop_emphasis(text):
    def edge(ch):
        return ch.isspace() or unicodedata.category(ch)[0] in "PS" or ch in "\ue000\ue001"

    openers, dropped, rejected = [], set(), {}
    for run in re.finditer(r"_+|\*+", text):
        start, end = run.span()
        marker, size = text[start], end - start
        before, after = text[start - 1:start] or " ", text[end:end + 1] or " "
        opens = not after.isspace() and (edge(before) or marker == "*" and not edge(after))
        closes = not before.isspace() and (edge(after) or marker == "*" and not edge(before))
        both = opens and closes
        key = marker, both, size % 3
        floor = rejected.get(key, 0)
        index = len(openers) - 1
        while closes and start < end and index >= 0:
            left, right, length, opener_both = openers[index]
            if left < floor:
                break
            if text[left] != marker or ((both or opener_both) and (length + size) % 3 == 0 and length % 3):
                index -= 1
                continue
            width = min(right - left, end - start)
            dropped.update(range(right - width, right), range(start, start + width))
            start += width
            del openers[index:]
            if right - width > left:
                openers.append((left, right - width, length, opener_both))
            index -= 1
        if closes and start < end:
            rejected[key] = run.start()
        if opens and start < end:
            openers.append((start, end, size, both))
    return "".join(ch for position, ch in enumerate(text) if position not in dropped)


def heading_text(title):
    literals = []

    def protect(value):
        literals.append(value)
        return f"\ue000{len(literals) - 1}\ue001"

    def literal(match):
        if match["unpaired"]:
            return match[0]
        if match["destination"] is not None and match.start() - 2 not in label_ends(match.string):
            return HEADING_LITERAL.sub(literal, match[0])
        code = match["code"]
        if code and code.startswith(" ") and code.endswith(" ") and code.strip(" "):
            code = code[1:-1]
        entity = match["entity"]
        if entity:
            entity = html.unescape(entity) if entity.startswith("&#") else html.entities.html5.get(entity[1:], entity)
        return protect(match["escaped"] or code or match["destination"] or match["autolink"] or match["marker"] or entity or "")

    def render_heading_text(text):
        return re.sub("\ue000(\\d+)\ue001", lambda match: literals[int(match[1])], drop_emphasis(text))

    title = MARKDOWN_LINK.sub(lambda match: protect(render_heading_text(match[1])), HEADING_LITERAL.sub(literal, title.strip(" \t")))
    return render_heading_text(title)


def heading_anchors(text):
    """The fragments GitHub gives the headings of a Markdown document: text without its markup, lowercase, punctuation dropped,
    spaces turned into hyphens, and -1, -2, ... for a repeated heading. ATX and Setext headings count; headings and their Setext
    underline inside code blocks are not headings."""
    code = code_lines(text)
    lines = text.split("\n")
    seen, anchors = {}, set()

    def record(title):
        title = heading_text(title).lower()
        base = "".join("-" if ch == " " else ch for ch in title
                       if ch.isalnum() or ch in "-_ " or unicodedata.category(ch).startswith("M"))
        count = seen.get(base, 0)
        anchor = f"{base}-{count}" if count else base
        while anchor in anchors:
            count += 1
            anchor = f"{base}-{count}"
        anchors.add(anchor)
        seen[base] = count + 1

    paragraph = []
    for number, line in enumerate(lines, 1):
        stripped = line.removesuffix("\r")
        if number in code or not stripped.strip():
            paragraph = []
            continue
        match = HEADING.match(stripped)
        if match:
            record(match.group(2))
            paragraph = []
            continue
        if SETEXT.match(stripped):
            if paragraph:
                record(" ".join(paragraph))
            paragraph = []
            continue
        title = setext_title(stripped)
        if title:
            paragraph.append(title)
        else:
            paragraph = []
    return anchors


def fragment_links(path, text):
    """Relative links with a fragment, as (target, file the link points at, decoded fragment). A link to the same document has no file part."""
    result = []
    for match in LINK.finditer(link_syntax(text)):
        target = text[match.start(1):match.end(1)]
        if target.startswith("<"):
            target = target[1:-1]
        target = BACKSLASH_ESCAPE.sub(r"\1", target)
        if not target or re.match(r"[A-Za-z][A-Za-z0-9+.-]*:|//", target) or "#" not in target:
            continue
        file_part, fragment = target.split("#", 1)
        file_part = file_part.split("?", 1)[0]
        if not fragment:
            continue
        if not file_part:
            resolved = path
        else:
            decoded = unquote(file_part)
            resolved = posixpath.normpath(decoded.lstrip("/") if decoded.startswith("/") else str(PurePosixPath(path).parent / decoded))
        result.append((target, resolved, unquote(fragment)))
    return result


def is_debt(path):
    return path == DEBT or (path.startswith(DEBT_DIR) and path.endswith(".md") and "/" not in path[len(DEBT_DIR):])


def is_debt_fragment(path):
    return path.startswith(DEBT_CHANGES) and path.endswith(".md") and "/" not in path[len(DEBT_CHANGES):]


def link_bases(path, source):
    bases = {}
    base = f"{DEBT_DIR}fragment.md" if is_debt_fragment(path) else path
    for number, line in enumerate(source.removeprefix("﻿").split("\n"), 1):
        if is_debt_fragment(path) and line.startswith("# "):
            library = line[2:].strip()
            base = DEBT if library == PurePosixPath(DEBT).stem else f"{DEBT_DIR}{library}.md"
        bases[number] = base
    return bases


def long_debt_entry(text):
    return text.startswith("- ") and len(text) > DEBT_ENTRY_LIMIT


def debt_labels(text):
    match = DEBT_LABEL_TRAILER.search(text)
    return [label.strip() for label in match.group(1).split(",") if label.strip()] if match else []


def debt_entries(text):
    entries = {}
    start = None
    blanks = []
    for number, line in enumerate(text.split("\n"), 1):
        if line.startswith("- "):
            start = number
            entries[start] = [line]
            blanks = []
        elif start is not None and line.startswith((" ", "\t")):
            entries[start] += blanks + [line]
            blanks = []
        elif line.strip():
            start = None
        else:
            blanks.append(line)
    return {number: "\n".join(lines) for number, lines in entries.items()}


def debt_name(text):
    match = DEBT_TARGET.search(text)
    if not match:
        return None
    parts = match.group(1).split("/")
    return parts[3] if parts[1:3] == ["libs", "prx"] and len(parts) > 3 else parts[1]


def silent_stub_debt(text, path=DEBT):
    debt = []
    section_level = 0
    for line in text.splitlines():
        heading = re.match(r"^(#{1,6})\s+(.+?)\s*$", line)
        if heading:
            level = len(heading[1])
            if heading[2] == "Silent stubs":
                section_level = level
            elif level <= section_level:
                section_level = 0
        if section_level:
            debt.append((line, links(path, line)))
    return debt


def block(lines, start):
    _, indent, _, _ = lines[start]
    end = start + 1
    while end < len(lines) and lines[end][1] > indent:
        end += 1
    return lines[start + 1:end]


def flow_mapping(value):
    tokens = re.findall(r'''"(?:\\.|[^"\\])*"|'(?:''|[^'])*'|[^{}\[\],:\s]+|[{}\[\],:]''', value)
    if not tokens or tokens[0] != "{" or tokens[-1] != "}":
        return {}
    result = {}
    stack = []
    start, colon = 1, None
    for index, token in enumerate(tokens):
        if token in ("{", "["):
            stack.append(token)
        elif token in ("}", "]"):
            if not stack or stack.pop() != ("{" if token == "}" else "["):
                return {}
            if not stack and index != len(tokens) - 1:
                return {}
        if len(stack) == 1 and token == ":" and colon is None:
            colon = index
        if (len(stack) == 1 and token == ",") or (not stack and token == "}"):
            if colon == start + 1:
                result[tokens[start].strip("'\"")] = " ".join(tokens[colon + 1:index])
            elif start != index:
                return {}
            start, colon = index + 1, None
    return result if not stack else {}


def pull_request_filtered(lines, trigger, source=()):
    _, _, _, value = trigger
    if value:
        if value.lstrip().startswith("{"):
            triggers = flow_mapping(value)
            return "pull_request" not in triggers or bool({"paths", "paths-ignore"} & flow_mapping(triggers["pull_request"]).keys())
        return "pull_request" not in re.findall(r"[A-Za-z_]+", value)
    triggers = block(lines, lines.index(trigger))
    if not triggers:
        items = []
        for text in source[trigger[0]:]:
            text = re.sub(r"(^|\s)#.*", "", text).rstrip()
            if not text:
                continue
            item = re.fullmatch(r"\s*-\s+(.*)", text)
            if not item:
                break
            items.append(item[1].strip("'\""))
        return "pull_request" not in items
    for index, (_, indent, name, value) in enumerate(triggers):
        if name == "pull_request" and indent == triggers[0][1]:
            if value:
                return bool({"paths", "paths-ignore"} & flow_mapping(value).keys())
            return any(entry[2] in ("paths", "paths-ignore") for entry in block(triggers, index))
    return True


def field(source, entry):
    number, indent, _, value = entry
    for line in (line for line in source[number:] if line.strip()):
        if len(line) - len(line.lstrip(" ")) <= indent:
            break
        value += " " + line.strip()
    return value


def jobs(lines, source):
    top = [index for index, entry in enumerate(lines) if entry[1] == 0 and entry[2] == "jobs"]
    if not top:
        return []
    entries = block(lines, top[0])
    result = []
    for index, (number, indent, name, _) in enumerate(entries):
        if indent != entries[0][1]:
            continue
        children = block(entries, index)
        child = min((entry[1] for entry in children), default=indent + 2)
        fields = {entry[2]: field(source, entry) for entry in children if entry[1] == child}
        result.append((number, name, re.findall(r"[A-Za-z0-9_-]+", fields.get("needs", "")), fields.get("if", "")))
    return result


def listed(debt, name, path):
    own = PurePosixPath(path).parts[:4]
    for text, targets in debt:
        for _, resolved in targets:
            if resolved == path or (PurePosixPath(resolved).parts[:4] == own and re.search(rf"\b{name}\b", text)):
                return True
    return False


def library(path):
    return PurePosixPath(path).parts[3]


def symbol_nid(name):
    if name.endswith(("_nid_no_patch", "_nid_no_patch_cut")) or name.startswith("SDL_"):
        return None
    base = re.sub(r"_nid_disambig\d+$", "", name.removesuffix(NID_POSTFIX))
    return compute_nid(base) if base else None


def asm_exports(text):
    if "ASM_FUNCTION" not in text:
        return {}
    tokens = [match for match in CPP_TOKEN.finditer(text) if match.group("comment") is None]
    exports = defaultdict(list)
    for index, match in enumerate(tokens[:-2]):
        name = tokens[index + 2].group()[1:-1]
        if match.group() in ("APS5_ASM_FUNCTION", "APS5_SIGNAL_ASM_FUNCTION") and tokens[index + 1].group() == "(" and tokens[index + 2].group("string") is not None and IDENTIFIER.fullmatch(name):
            exports[text.count("\n", 0, tokens[index + 2].start()) + 1].append(name)
    return exports


def nid_symbols(text):
    tokens = [match for match in CPP_TOKEN.finditer(text) if match.group("comment") is None]
    names = []
    for index, match in enumerate(tokens):
        token, following = match.group(), tokens[index + 1:index + 3]
        if token == "APS5_VABI" and following and IDENTIFIER.fullmatch(following[0].group()):
            names.append(following[0].group())
        elif match.group("code") is not None and token.endswith(NID_POSTFIX):
            names.append(token)
        elif token in ("APS5_ASM_FUNCTION", "APS5_SIGNAL_ASM_FUNCTION") and len(following) == 2 and following[0].group() == "(" and following[1].group("string") is not None:
            names.append(following[1].group()[1:-1])
    return [name for name in dict.fromkeys(names) if symbol_nid(name)]


def allowed_notes(path):
    p = PurePosixPath(path)
    if p.name.lower() in AGENT_FILES:
        return path == "AGENTS.md"
    parent = f"/{p.parent.as_posix().lower()}/"
    if any(f"/{folder}/" in parent for folder in AGENT_FOLDERS):
        return False
    if p.suffix.lower() not in NOTES:
        return None
    return path in ("README.md", "CONTRIBUTING.md") or p.parts[0] == ".github" or p.parts[:2] in (("docs", "dev"), ("docs", "user"), ("docs", "translations"))


def python_comments(text):
    try:
        tokens = list(tokenize.generate_tokens(io.StringIO(text.removeprefix("\ufeff")).readline))
    except (tokenize.TokenError, SyntaxError):
        return None
    return {token.start[0] for token in tokens if token.type == tokenize.COMMENT}


def cmake_comments(text):
    lines = set()
    for match in CMAKE_TOKEN.finditer(text):
        if match.group("comment") is not None:
            first = text.count("\n", 0, match.start()) + 1
            lines.update(range(first, first + match.group().count("\n") + 1))
    return lines


def _blank_span(raw):
    return _NON_NEWLINE.sub(lambda match: " " * (match.end() - match.start()), raw) if "\n" in raw else " " * len(raw)


def cmake_code(text):
    return CMAKE_TOKEN.sub(lambda match: match.group() if match.group().startswith("\\") else _blank_span(match.group()), text)


def _numeric_token_end(text, pos, floor):
    if pos <= floor or text[pos - 1] not in _NUM_PREFIX_CHARS:
        return None
    newline = text.rfind("\n", floor, pos)
    cursor = floor if newline < 0 else newline + 1
    while cursor < pos:
        ch = text[cursor]
        if ch in _ASCII_IDENT and not ("0" <= ch <= "9"):
            cursor += 1
            while cursor < pos and text[cursor] in _ASCII_IDENT:
                cursor += 1
            continue
        if _NUMERIC_START.match(text, cursor):
            end = _NUM_TAIL.match(text, cursor + 1).end()
            if end >= pos:
                return end
            cursor = end
            continue
        cursor += 1
    return None


def _prefix_start(text, quote_pos, floor, raw):
    prefix_end = quote_pos - 1 if raw else quote_pos
    if raw and (prefix_end < floor or text[prefix_end] != "R"):
        return None
    if prefix_end > floor and text[prefix_end - 1] in _ASCII_IDENT:
        if prefix_end >= floor + 2 and text[prefix_end - 2:prefix_end] == "u8":
            start = prefix_end - 2
            if start == floor or text[start - 1] not in _ASCII_IDENT:
                return start
        elif text[prefix_end - 1] in ("u", "U", "L"):
            start = prefix_end - 1
            if start == floor or text[start - 1] not in _ASCII_IDENT:
                return start
        return None if raw else quote_pos
    return prefix_end


def cpp_mask(match, preserve_comments=False):
    if match.group("code") is not None or preserve_comments and match.group("comment") is not None:
        return match.group()
    blank = _blank_span(match.group())
    return blank if match.group("comment") is not None else '""' + blank[2:]


def cpp_text(text, preserve_comments=False):
    if "/" not in text and '"' not in text and "'" not in text:
        return text
    out = []
    pos = 0
    length = len(text)
    search = _NON_CODE_TRIGGER.search
    while pos < length:
        match = search(text, pos)
        if match is None:
            out.append(text[pos:])
            break
        start = match.start()
        ch = text[start]
        if ch == "/":
            end = match.end()
            if preserve_comments:
                out.append(text[pos:end])
            else:
                out.append(text[pos:start])
                out.append(_blank_span(text[start:end]))
            pos = end
            continue
        if ch == "'":
            num_end = _numeric_token_end(text, start, pos)
            if num_end is not None and num_end > start:
                out.append(text[pos:num_end])
                pos = num_end
                continue
            token_start = start if num_end == start else _prefix_start(text, start, pos, False)
            if token_start is not None:
                char_match = _CHAR_TAIL.match(text, start)
                if char_match is not None:
                    end = char_match.end()
                    out.append(text[pos:token_start])
                    out.append('""' + _blank_span(text[token_start:end])[2:])
                    pos = end
                    continue
            out.append(text[pos:start + 1])
            pos = start + 1
            continue
        num_end = _numeric_token_end(text, start, pos) if start > pos and text[start - 1] in _QUOTE_PREFIX_ENDS else None
        if num_end != start:
            raw_start = _prefix_start(text, start, pos, True)
            if raw_start is not None:
                raw_head = _RAW_HEAD.match(text, start)
                if raw_head is not None:
                    closing = ")" + raw_head.group("delim") + '"'
                    close_pos = text.find(closing, raw_head.end())
                    if close_pos != -1:
                        end = close_pos + len(closing)
                        out.append(text[pos:raw_start])
                        out.append('""' + _blank_span(text[raw_start:end])[2:])
                        pos = end
                        continue
        token_start = start if num_end == start else _prefix_start(text, start, pos, False)
        if token_start is not None:
            str_match = _STRING_TAIL.match(text, start)
            if str_match is not None:
                end = str_match.end()
                out.append(text[pos:token_start])
                out.append('""' + _blank_span(text[token_start:end])[2:])
                pos = end
                continue
        out.append(text[pos:start + 1])
        pos = start + 1
    return "".join(out)


def license_run(source, expanded, index):
    if expanded[index].strip():
        return False
    start = end = index
    while start > 0 and not expanded[start - 1].strip() and source[start - 1].strip():
        start -= 1
    while end + 1 < len(expanded) and not expanded[end + 1].strip() and source[end + 1].strip():
        end += 1
    return bool(LICENSE_MARKER.search("\n".join(source[start:end + 1])))


def cpp_pieces(text):
    end = 0
    for match in CPP_TOKEN.finditer(text):
        yield text[end:match.start()]
        yield cpp_mask(match)
        end = match.end()
    yield text[end:]


def expand_abi_aliases(text):
    aliases = {}

    def expand(match):
        name = match.group()
        seen = set()
        while name in aliases and name not in seen and name != "APS5_VABI":
            seen.add(name)
            name = aliases[name]
        return "APS5_VABI" if name == "APS5_VABI" else match.group()

    lines = []
    for line in text.split("\n"):
        directive = re.match(r"^[\s\ufeff]*#\s*(define|undef)\s+([A-Za-z_]\w*)(.*)$", line)
        if directive:
            action, name, value = directive.groups()
            aliases.pop(name, None)
            replacement = re.fullmatch(r"\s+([A-Za-z_]\w*)\s*", value)
            if action == "define" and replacement:
                aliases[name] = replacement.group(1)
            lines.append(line)
        else:
            lines.append(IDENTIFIER.sub(expand, line) if aliases else line)
    return "\n".join(lines)


def integer_literal(text):
    digits = text.replace("'", "").lower()
    if digits.startswith(("0x", "0b")):
        return int(digits, 0)
    return int(digits, 8 if len(digits) > 1 and digits[0] == "0" else 10)


def brace_scopes(text):
    stack, scopes, boundary = [], [], -1
    for index, character in enumerate(text):
        if character not in "{};":
            continue
        if character == "{":
            head = text[boundary + 1:index]
            outer = next((key[1] for _, key in reversed(stack) if key and key[0] == "namespace"), "")
            match = NAMESPACE.search(head)
            if match and re.search(r"\binline\s+namespace\b", head):
                key = ("namespace", outer)
            elif match:
                key = ("namespace", outer + "::" + re.sub(r"\binline\b|\s+", "", match.group(1) or "{anonymous}"))
            else:
                key = None if LINKAGE.search(head) else ("block", index)
            stack.append((index, key))
        elif character == "}" and stack:
            start, key = stack.pop()
            scopes.append((start, index, key))
        boundary = index
    return scopes


def scope_chain(scopes, position):
    chain = []
    for _, _, key in sorted((scope for scope in scopes if scope[0] < position < scope[1]), reverse=True):
        if key and key[0] == "namespace":
            parts = key[1].split("::")
            chain.extend(prefix for prefix in (("namespace", "::".join(parts[:count])) for count in range(len(parts), 1, -1)) if prefix not in chain)
        elif key:
            chain.append(key)
    return chain + [("namespace", "")]


def named_constants(text):
    scopes = brace_scopes(text)
    definitions = [(match.group(1), integer_literal(match.group(2)), match.start(), scope_chain(scopes, match.start())[0]) for match in CONSTANT.finditer(text)]
    return definitions, scopes


def constant_value(constants, name, position):
    definitions, scopes = constants
    chain = scope_chain(scopes, position)
    visible = [(-chain.index(scope), start, value) for found, value, start, scope in definitions if found == name and start < position and scope in chain]
    return max(visible)[2] if visible else 0


def over_aligned(text, constants=((), ()), offset=0):
    for match in ALIGNAS.finditer(text):
        value = integer_literal(match.group(1)) if match.group(1) else constant_value(constants, match.group(2), offset + match.start())
        if value > ALIGNMENT_LIMIT:
            return match.group(0)
    return None


def class_scope(text, scope):
    if scope[0] != "block":
        return False
    head = re.sub(r"(?m)^[ \t]*#.*$", "", re.split(r"[;{}]", text[:scope[1]])[-1])
    return bool(re.match(r"\s*(?:(?:public|protected|private)\s*:\s*)*(?:template\s*<[^>]*>\s*)?(?:struct|class|union)\b", head))


def visible_scope(key):
    return ("namespace", key[1].replace("::{anonymous}", "")) if key and key[0] == "namespace" else key


def initializer_entries(text, position):
    opening = re.match(r"\s*=?\s*\{", text[position:])
    if not opening:
        return None
    depth, items, content, end = 0, 0, False, len(text)
    for index in range(position + opening.end(), len(text)):
        character = text[index]
        if character in "([{":
            depth += 1
        elif character in ")]}":
            if depth == 0:
                end = index + 1
                break
            depth -= 1
        elif character == "," and depth == 0:
            items, content = items + 1, False
            continue
        content = content or not character.isspace()
    return items + content, end


def parameter_body(text, scopes, position):
    """("parameter" or "condition", the brace of the body that follows the parentheses holding position, -1 when none follows,
    where the statement or declaration starts), or None when position is not inside parentheses of its block. A for, if, while or
    switch holds a condition, not parameters."""
    inner = max((start for start, end, _ in scopes if start < position < end), default=-1)
    depth, paren = 0, None
    for index in range(position - 1, inner, -1):
        if text[index] == ")":
            depth += 1
        elif text[index] == "(":
            if depth == 0:
                paren = index
                break
            depth -= 1
    if paren is None:
        return None
    control = re.search(r"\b(?:for|if(?:\s+constexpr)?|while|switch)\s*$", text[:paren])
    kind, start = ("condition", control.start()) if control else ("parameter", paren)
    depth = 0
    for index in range(paren, len(text)):
        if text[index] == "(":
            depth += 1
        elif text[index] == ")":
            depth -= 1
            if depth == 0:
                tail = re.match(r"[^;{}]*", text[index + 1:]).end() + index + 1
                return kind, tail if tail < len(text) and text[tail] == "{" else -1, start
    return kind, -1, start


def short_heap_tables(text):
    scopes = brace_scopes(text)
    tables = []
    for match in HEAP_TABLE.finditer(text):
        name = match.group("array_name") or match.group("auto_name") or match.group("c_name")
        size = match.group("array_size") or match.group("auto_size") or match.group("c_size")
        scope = visible_scope(scope_chain(scopes, match.start())[0])
        entries = integer_literal(re.sub(r"[uUlLzZ]+$", "", size)) if size else None
        holder = parameter_body(text, scopes, match.start())
        visible_until, last = len(text), match.end()
        if holder is not None and holder[0] == "parameter":
            if holder[1] < 0:
                continue
            scope = ("block", holder[1])
            if match.group("c_name"):
                entries = HEAP_TABLE_ENTRIES
        elif holder is not None:
            visible_until = env_reference._statement_end(text, holder[2]) + 1
        if entries is None:
            initializer = initializer_entries(text, match.end())
            if initializer is None:
                continue
            entries, last = initializer
        tables.append((name, entries, match.start(), match.end(), last, scope, visible_until))
    found = set()
    for call in HEAP_REGISTER.finditer(text):
        chain = [visible_scope(key) for key in scope_chain(scopes, call.start())]
        visible = [(-chain.index(scope), start if start < call.start() else -start, start, end, last, entries)
                   for name, entries, start, end, last, scope, visible_until in tables
                   if name == call.group(1) and scope in chain and call.start() < visible_until
                   and (start < call.start() or class_scope(text, scope))]
        if visible:
            *_, start, end, last, entries = max(visible)
            if entries < HEAP_TABLE_ENTRIES:
                found.add((text.count("\n", 0, start) + 1, text.count("\n", 0, last) + 1, " ".join(text[start:end].split())))
    return sorted(found)


def function_span(lines, start):
    body, depth, end = None, 0, start
    for piece in cpp_pieces("\n".join(lines[start:start + 400])):
        for character in piece:
            if character == "\n":
                end += 1
            if body is None:
                if character == ";":
                    return None
                if character == "{":
                    body, depth = [], 1
                continue
            depth += {"{": 1, "}": -1}.get(character, 0)
            if depth == 0:
                return re.sub(r"\s+", " ", "".join(body)).replace(" ", ""), end
            body.append(character)
    return None


def function_body(lines, start):
    span = function_span(lines, start)
    return None if span is None else span[0]


def summary_cell(text):
    return re.sub(r"([\\`*_\[\]|~:])", r"\\\1", html.escape(text, quote=False))


def output(check, repo):
    errors = 0
    rows = []
    actions = os.environ.get("GITHUB_ACTIONS") == "true"
    for rule, path, line, detail in sorted(check.findings, key=lambda f: (not f[1], f[1], f[2], f[0])):
        level, doc, message = RULES[rule]
        errors += level == "error"
        text = f"{message}" + (f": {detail}" if detail else "")
        if actions:
            escaped_path = path.replace("%", "%25").replace("\r", "%0D").replace("\n", "%0A").replace(":", "%3A").replace(",", "%2C")
            location = f" file={escaped_path},line={max(line, 1)}," if path else " "
            print(f"::{level}{location}title={rule}::" + text.replace("%", "%25").replace("\r", "%0D").replace("\n", "%0A"))
        else:
            print(f"{path or '(pull request)'}{f':{line}' if line else ''}: {level}: [{rule}] {text}")
        where = f"`{path}:{line}`" if line else f"`{path}`" if path else ""
        rows.append(f"| {level} | [{rule}](https://github.com/{repo}/blob/main/{doc}) | {where} | {summary_cell(text)} |")
    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary:
        with open(summary, "a", encoding="utf-8") as out:
            if rows:
                out.write("| Level | Rule | Where | What |\n|---|---|---|---|\n" + "\n".join(rows) + "\n")
            else:
                out.write("All conventions checks passed.\n")
    print(f"{len(rows)} findings, {errors} errors; GitHub shows at most 10 error annotations, the job summary lists all"
          if rows else "All conventions checks passed.")
    return 1 if errors else 0


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    if hasattr(sys.stderr, "reconfigure"):
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    parser = argparse.ArgumentParser(description="check a branch against the contributing rules; errors fail the check")
    parser.add_argument("--base", help="branch the pull request targets (default: upstream/main, then origin/main, then main)")
    parser.add_argument("--head", default="HEAD")
    parser.add_argument("--title", help="pull request title to check")
    parser.add_argument("--body", help="file with the pull request description to check")
    parser.add_argument("--event", default=os.environ.get("GITHUB_EVENT_PATH"), help="GitHub event JSON (set in CI)")
    args = parser.parse_args()
    event = {}
    if args.event:
        try:
            event = json.loads(Path(args.event).read_text(encoding="utf-8"))
        except (OSError, ValueError, RecursionError) as error:
            parser.error(f"--event {args.event}: {error}")
        if not isinstance(event, dict):
            parser.error(f"--event {args.event}: not a JSON object")
        pr = event.get("pull_request")
        if "pull_request" in event and not (isinstance(pr, dict) and isinstance(pr.get("title"), str) and isinstance(pr.get("body", 0), (str, type(None)))):
            parser.error(f"--event {args.event}: pull_request needs a title string and a body string or null")
    body = ""
    if args.body:
        try:
            body = Path(args.body).read_text(encoding="utf-8-sig")
        except (OSError, ValueError) as error:
            parser.error(f"--body {args.body}: {error}")
    try:
        base = base_ref.resolve(".", args.base)
    except ValueError as error:
        parser.error(str(error))
    check = Check(base, args.head)
    check.code()
    check.build()
    check.shaders()
    check.assembly()
    check.repository()
    check.docs()
    check.debt_entries()
    check.debt_fragments()
    check.workflows()
    check.commits()
    check.env_reference()
    pr = event.get("pull_request")
    if pr:
        check.pull_request(pr["title"], pr["body"])
    elif args.title is not None or args.body:
        check.pull_request(args.title or "", body, check_title=args.title is not None, check_body=bool(args.body))
    raise SystemExit(output(check, os.environ.get("GITHUB_REPOSITORY", "boykopovar/AnyPS5")))
