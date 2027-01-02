from collections import defaultdict
import argparse
import ast
import errno
import fnmatch
import io
import itertools
import json
import os
import re
import shlex
import subprocess
import symtable
import sys
from pathlib import Path

TEST_OUTPUT = r"tests[\\/]"
_TEST_EXEC_PATH = re.compile(rf"^{TEST_OUTPUT}(?:.*[\\/])?([^\\/]+)$")
SCOPE_START = {"if", "foreach", "while", "function", "macro", "block"}
COMMAND = re.compile(r"^\s*(add_test|set_tests_properties|set_property|subdirs|if|elseif|else|endif|foreach|endforeach|while|endwhile|function|endfunction|macro|endmacro|block|endblock)\s*\(", re.M | re.I)
_COMMAND_HINT = re.compile(r"(?:add_test|set_tests_properties|set_property|subdirs|if|elseif|else|endif|foreach|endforeach|while|endwhile|function|endfunction|macro|endmacro|block|endblock)\s*\(", re.I)
ARGUMENT = re.compile(r'"(?:\\.|[^"\\])*"|\[(?P<equals>=*)\[.*?\](?P=equals)\]|[^\s()]+', re.S)
LEXICAL = re.compile(r'\\.|"(?:\\.|[^"\\])*"|\[(?P<literal_equals>=*)\[.*?\](?P=literal_equals)\]'
                     r'|(?P<comment>\#\[(?P<comment_equals>=*)\[.*?\](?P=comment_equals)\]|\#[^\n]*)', re.S)
_PAREN = re.compile(r"[()]")
_QUOTE_ESCAPE = re.compile(r"\\(\r?\n|.)", re.S)
_QUOTE_ESCAPES = {"\n": "", "\r\n": "", "n": "\n", "r": "\r", "t": "\t", ";": r"\;"}
_ENV_ASSIGN = re.compile(r"^[A-Za-z_]\w*=")
_PATH_SPLIT = re.compile(r"[\\/]")
_YAML_SEQUENCE = re.compile(r"-\s+")
_YAML_KEY = re.compile(r"(['\"]?)([A-Za-z_][\w.-]*)\1\s*:(?:\s+(.*)|$)")
_YAML_INDENT = re.compile(r"[1-9]")
_YAML_SCALAR = re.compile(r'''(?:"((?:\\.|[^"\\])*)"|'((?:''|[^'])*)')(?:\s+#.*)?\s*''')
_YAML_ESCAPE = re.compile(r"\\(x[0-9a-fA-F]{2}|u[0-9a-fA-F]{4}|U[0-9a-fA-F]{8}|.)")
_YAML_ESCAPES = {"0": "\0", "a": "\a", "b": "\b", "t": "\t", "n": "\n", "v": "\v", "f": "\f", "r": "\r",
                 "e": "\x1b", " ": " ", "\t": "\t", '"': '"', "/": "/", "\\": "\\", "N": "\x85", "_": "\xa0",
                 "L": "\u2028", "P": "\u2029"}
_HASH_COMMENT = re.compile(r"\s#")
_SHELL_WORD = r'''(?:\\[\s\S]|"(?:\\[\s\S]|[^"\\])*"|'[^']*'|[^ \t\n;&|()<>"'\\])+'''
_SHELL_BOUNDARY = re.compile(
    r"\\\n|"
    rf"(?P<redirection>(?:(?:(?<![\w./-])\d+)?(?:>>?|<)[&|]?|&>>?)[ \t]*{_SHELL_WORD})"
    rf"|(?P<separator>[;&|()\n]+)|(?P<comment>#[^\n]*)|{_SHELL_WORD}")
_TEST_SCRIPT_NAME = re.compile(r"^test_\w+\.py$")

KNOWN_UNRUN = set()
SANITIZER_SKIPPED_LIBRARIES = {"libSceAddressSanitizer"}
SET_VARIABLE = re.compile(r'^[ \t]*set\(\s*(\w+)\s+"?([^"\s()]+)"?\s*\)', re.M | re.I)
ASSIGNED_VARIABLE = re.compile(r'^[ \t]*set\(\s*(\w+)', re.M | re.I)
VARIABLE = re.compile(r"\$\{(\w+)\}")
SCRIPT = re.compile(r"(?<![\w./-])(?:[\w.-]+/)*test_\w+\.py(?![\w./-])")
EXPORTED = re.compile(r"\bAPS5_VABI\s+[A-Za-z_]\w*\s*\([^;{}]*\)\s*(?:noexcept\s*)?(?:->\s*[^;{]+)?(?:try\s*)?\{")
DEFINED = re.compile(EXPORTED.pattern.replace(r"[A-Za-z_]\w*", r"([A-Za-z_]\w*)", 1))
ASSEMBLED = re.compile(r'ASM_FUNCTION\s*\(\s*"(\w+)"')
ALIASED = re.compile(r'\bAPS5_EXPORT\s*\(\s*"[^"]*"\s*,\s*(\w+)\s*\)')
INCLUDED_SOURCE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*"([^"]+\.cpp)"', re.M)
COMPILE_FLAG = re.compile(r"(?:^|\s)[-/]c(?:\s|$)")

CPP_TOKEN = re.compile(
    r'(?P<comment>//[^\n]*|/\*[\s\S]*?\*/)'
    r'|(?P<raw>(?:u8|u|U|L)?R"(?P<delimiter>[^\s()\\]{0,16})\([\s\S]*?\)(?P=delimiter)")'
    r'|(?P<string>(?:u8|u|U|L)?"(?:\\[\s\S]|[^"\\])*")'
    r"|(?P<char>(?:u8|u|U|L)?'(?:\\[\s\S]|[^'\\])*')"
    r"|(?P<code>(?:[0-9]|\.[0-9])[A-Za-z0-9_.']*|[A-Za-z_][A-Za-z0-9_]*|\S)")
_NON_CODE_TRIGGER = re.compile(r'//|/\*|"|\'')
_RAW_BODY = re.compile(r'"(?P<delimiter>[^\s()\\]{0,16})\([\s\S]*?\)(?P=delimiter)"')
_STRING_BODY = re.compile(r'"(?:\\[\s\S]|[^"\\])*"')
_CHAR_BODY = re.compile(r"'(?:\\[\s\S]|[^'\\])*'")
_CODE_TOKEN = re.compile(r"(?:[0-9]|\.[0-9])[A-Za-z0-9_.']*|[A-Za-z_][A-Za-z0-9_]*|\S")
_PRE_TOKEN_CHARS = frozenset("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.'")
_STRING_PREFIXES = frozenset(("u8", "u", "U", "L"))
_RAW_PREFIXES = frozenset(("R", "u8R", "uR", "UR", "LR"))


def _blank_span(span, fill=" "):
    if "\n" not in span:
        return fill * len(span)
    return "\n".join(fill * len(line) for line in span.split("\n"))


def _token_before(text, index, floor):
    scan_start = index
    while scan_start > floor and text[scan_start - 1] in _PRE_TOKEN_CHARS:
        scan_start -= 1
    if scan_start == index:
        return None, None, index
    last_start = index
    last_token = None
    for token in _CODE_TOKEN.finditer(text, scan_start):
        if token.start() >= index:
            break
        if token.end() > index:
            return token.start(), token.group(), token.end()
        last_start = token.start()
        last_token = token.group()
        if token.end() == index:
            return last_start, last_token, index
    return None, None, index


def cpp_source(text, keep_strings=False):
    if "\\\n" in text:
        text = text.replace("\\\n", "")
    if "\\\r\n" in text:
        text = text.replace("\\\r\n", "")
    out = []
    pos = 0
    cursor = 0
    floor = 0
    no_block_close = False
    length = len(text)
    while cursor < length:
        trigger = _NON_CODE_TRIGGER.search(text, cursor)
        if trigger is None:
            break
        index = trigger.start()
        token = trigger.group()
        if token == "//":
            end = text.find("\n", index + 2)
            if end == -1:
                end = length
            out.append(text[pos:index])
            out.append(" " * (end - index))
            pos = cursor = floor = end
        elif token == "/*":
            if no_block_close:
                cursor = floor = index + 2
                continue
            close = text.find("*/", index + 2)
            if close == -1:
                no_block_close = True
                cursor = floor = index + 2
                continue
            end = close + 2
            out.append(text[pos:index])
            out.append(_blank_span(text[index:end]))
            pos = cursor = floor = end
        elif token == '"':
            tok_start, tok_text, tok_end = _token_before(text, index, floor)
            if tok_end > index:
                cursor = floor = tok_end
                continue
            if tok_text in _RAW_PREFIXES:
                raw_match = _RAW_BODY.match(text, index)
                if raw_match is not None:
                    end = raw_match.end()
                    out.append(text[pos:tok_start])
                    out.append(_blank_span(text[tok_start:end]))
                    pos = cursor = floor = end
                    continue
            str_match = _STRING_BODY.match(text, index)
            if str_match is not None:
                start = tok_start if tok_text in _STRING_PREFIXES else index
                end = str_match.end()
                if not keep_strings:
                    out.append(text[pos:start])
                    out.append(_blank_span(text[start:end]))
                    pos = end
                cursor = floor = end
            else:
                cursor = floor = index + 1
        else:
            tok_start, tok_text, tok_end = _token_before(text, index, floor)
            if tok_end > index:
                cursor = floor = tok_end
                continue
            char_match = _CHAR_BODY.match(text, index)
            if char_match is not None:
                start = tok_start if tok_text in _STRING_PREFIXES else index
                end = char_match.end()
                out.append(text[pos:start])
                out.append(_blank_span(text[start:end]))
                pos = cursor = floor = end
            else:
                cursor = floor = index + 1
    if not out:
        return text
    out.append(text[pos:])
    return "".join(out)


def read_cache(build):
    cache = Path(build) / "CMakeCache.txt"
    try:
        return cache.read_text(encoding="utf-8-sig").splitlines()
    except UnicodeDecodeError as error:
        raise ValueError(f"{cache}: {error}") from error


def ninja(build):
    program, generator = None, None
    configurations = []
    for line in read_cache(build):
        if line.startswith("CMAKE_MAKE_PROGRAM:"):
            program = line.partition("=")[2]
        elif line.startswith("CMAKE_GENERATOR:"):
            generator = line.partition("=")[2]
        elif line.startswith("CMAKE_CONFIGURATION_TYPES:"):
            configurations = list(filter(None, line.partition("=")[2].split(";")))
    if generator not in ("Ninja", "Ninja Multi-Config"):
        raise ValueError(f"test registration audit requires a Ninja generator, got {generator!r}")
    if not program or program.endswith("-NOTFOUND"):
        raise FileNotFoundError(f"CMAKE_MAKE_PROGRAM is not set in {Path(build) / 'CMakeCache.txt'}")
    encoding = "utf-8"
    if sys.platform == "win32":
        codepage = subprocess.run([program, "-t", "wincodepage"], capture_output=True, text=True,
                                  encoding="ascii", check=True).stdout.strip()
        encodings = {"Build file encoding: UTF-8": "utf-8", "Build file encoding: ANSI": "mbcs"}
        if codepage not in encodings:
            raise ValueError(f"unsupported Ninja build-file encoding: {codepage!r}")
        encoding = encodings[codepage]
    return program, encoding, configurations if generator == "Ninja Multi-Config" else []


def ninja_outputs(build, *arguments):
    program, encoding, configurations = ninja(build)
    manifests = [("-f", f"build-{configuration}.ninja") for configuration in configurations]
    for manifest in manifests or [()]:
        yield subprocess.run([program, "-C", str(build), *manifest, "-t", *arguments],
                             capture_output=True, text=True, encoding=encoding, check=True).stdout


def built(build):
    names = set()
    for output in ninja_outputs(build, "targets", "all"):
        for line in output.splitlines():
            path, _, rule = line.partition(": ")
            if "EXECUTABLE" not in rule:
                continue
            found = _TEST_EXEC_PATH.match(path)
            if not found:
                continue
            name = found.group(1)
            if name.endswith(".exe"):
                name = name[:-4]
            if name:
                names.add(name)
    return names


def compiled(build):
    sources = set()
    for database in ninja_outputs(build, "compdb"):
        for entry in json.loads(database):
            command = entry.get("command") or " ".join(entry.get("arguments", []))
            if not COMPILE_FLAG.search(command):
                continue
            file = Path(entry["file"])
            if not file.is_absolute():
                file = Path(entry["directory"]) / file
            sources.add(file.resolve())
    return sources


def skipped_libraries(build):
    enabled = False
    for line in read_cache(build):
        name, _, value = line.partition(":")
        on = value.partition("=")[2].strip().upper() in ("ON", "1", "TRUE", "YES", "Y")
        if name in ("ANYPS5_RELINKER_ONLY", "ANYPS5_BUILD_WASM") and on:
            return None
        if name in ("ANYPS5_ENABLE_ASAN", "ANYPS5_ENABLE_TSAN"):
            enabled = enabled or on
    return set(SANITIZER_SKIPPED_LIBRARIES) if enabled else set()


def source_directory(build):
    cache = Path(build) / "CMakeCache.txt"
    for line in read_cache(build):
        name, _, value = line.partition("=")
        if name == "CMAKE_HOME_DIRECTORY:INTERNAL" and value:
            return Path(value)
    raise ValueError(f"CMAKE_HOME_DIRECTORY is not set in {cache}")


def unbuilt_exports(root, sources, skipped=()):
    prx = (Path(root) / "core" / "libs" / "prx").resolve()
    built_sources = {source for source in sources if prx in source.parents}
    if not built_sources:
        return None
    pending = list(built_sources)
    while pending:
        source = pending.pop()
        try:
            text = source.read_text(encoding="utf-8", errors="replace")
        except OSError:
            continue
        if '.cpp"' not in text.replace("\\\n", "").replace("\\\r\n", ""):
            continue
        for name in INCLUDED_SOURCE.findall(cpp_source(text, keep_strings=True)):
            included = (source.parent / name).resolve()
            if included not in built_sources and included.is_file():
                built_sources.add(included)
                pending.append(included)
    unbuilt = []
    for file in sorted(prx.glob("*/**/*.cpp")):
        relative = file.relative_to(prx)
        if relative.parts[0] in skipped:
            continue
        if any(part in ("tests", "test") for part in relative.parts[1:-1]) or file.resolve() in built_sources:
            continue
        if EXPORTED.search(cpp_source(file.read_text(encoding="utf-8", errors="replace"))):
            unbuilt.append(Path("core/libs/prx") / relative)
    return unbuilt


def displaced_exports(root):
    prx = Path(root) / "core" / "libs" / "prx"
    libraries = defaultdict(dict)
    for file in sorted(prx.glob("*/**/*.cpp")):
        relative = file.relative_to(prx)
        if any(part in ("tests", "test") for part in relative.parts[1:-1]):
            continue
        text = file.read_text(encoding="utf-8", errors="replace")
        if "APS5_EXPORT" in text or "APS5_VABI" in text:
            libraries[relative.parts[0]][Path("core/libs/prx") / relative] = text
    displaced = []
    for texts in libraries.values():
        if not any("APS5_EXPORT" in text for text in texts.values()):
            continue
        sources = {path: cpp_source(text, keep_strings=True) for path, text in texts.items()}
        defined = {path: {*DEFINED.findall(source), *ASSEMBLED.findall(source)} for path, source in sources.items()}
        for path, source in sources.items():
            for name in ALIASED.findall(source):
                if name not in defined[path]:
                    displaced += [(path, name, other) for other in defined if name in defined[other]]
    return displaced


def _mask_cmake(content):
    content_parts = []
    code_parts = []
    pos = 0
    for match in LEXICAL.finditer(content):
        start, end = match.span()
        if start > pos:
            chunk = content[pos:start]
            content_parts.append(chunk)
            code_parts.append(chunk)
        token = match.group()
        if match.group("comment") is not None:
            blanked = _blank_span(token, " ")
            content_parts.append(blanked)
            code_parts.append(blanked)
        else:
            content_parts.append(token)
            code_parts.append(_blank_span(token, "_"))
        pos = end
    if not pos:
        return content, content
    tail = content[pos:]
    content_parts.append(tail)
    code_parts.append(tail)
    return "".join(content_parts), "".join(code_parts)


def commands(content):
    content = content.removeprefix("\ufeff")
    if _COMMAND_HINT.search(content) is None:
        return
    content, code = _mask_cmake(content)
    parsed_until = 0
    for command in COMMAND.finditer(code):
        if command.start() < parsed_until:
            continue
        name = command.group(1).lower()
        if name in SCOPE_START or name.removeprefix("end") in SCOPE_START or name in {"else", "elseif"}:
            depth = 1
            for paren in _PAREN.finditer(code, command.end()):
                depth += 1 if paren.group() == "(" else -1
                if depth == 0:
                    parsed_until = paren.end()
                    break
            else:
                raise ValueError(f"unterminated {name} command at position {command.start()}")
            if name != "foreach" or _PAREN.search(code, command.end(), paren.start()):
                yield name, []
                continue
        position, arguments = command.end(), []
        length = len(content)
        while position < length:
            ch = content[position]
            if ch.isspace():
                position += 1
                continue
            if ch == ")":
                parsed_until = position + 1
                yield name, arguments
                break
            if ch == "#":
                position = content.find("\n", position)
                if position < 0:
                    position = length
                continue
            token = ARGUMENT.match(content, position)
            if token is None:
                raise ValueError(f"invalid CTest argument at position {position}")
            argument = token.group(0)
            if argument.startswith('"'):
                inner = argument[1:-1]
                if "\\" in inner:
                    argument = _QUOTE_ESCAPE.sub(lambda match: _QUOTE_ESCAPES.get(match[1], match[1]), inner)
                else:
                    argument = inner
            elif token.group("equals") is not None:
                width = len(token.group("equals")) + 2
                argument = argument[width:-width].removeprefix("\n")
            arguments.append(argument)
            position = token.end()
        else:
            raise ValueError(f"unterminated {command.group(1)} command at position {command.start()}")


def testfile_commands(build):
    pending = [Path(build)]
    visited = set()
    while pending:
        try:
            directory = pending.pop().resolve()
        except RuntimeError:
            continue
        file = directory / "CTestTestfile.cmake"
        if directory in visited or not file.is_file():
            continue
        visited.add(directory)
        entries = list(commands(file.read_text(encoding="utf-8", errors="replace")))
        for command, arguments in entries:
            if command == "subdirs":
                pending.extend(directory / argument for argument in arguments)
        yield entries


def registered(build):
    names = set()
    for entries in testfile_commands(build):
        tests, latest = [], {}
        for command, arguments in entries:
            if command == "add_test" and arguments:
                test = [arguments[1:], False]
                tests.append(test)
                latest[arguments[0]] = test
            elif command == "set_tests_properties" and "PROPERTIES" in arguments:
                properties = arguments.index("PROPERTIES")
                values = arguments[properties + 1:]
                for key, value in zip(values[::2], values[1::2]):
                    if key == "DISABLED":
                        for name in arguments[:properties]:
                            if name in latest:
                                latest[name][1] = value.upper() in ("1", "ON", "YES", "TRUE", "Y")
        for arguments, disabled in tests:
            if disabled:
                continue
            for index, argument in enumerate(arguments):
                if index and (argument.startswith("-") or _ENV_ASSIGN.match(argument)):
                    continue
                base = _PATH_SPLIT.split(argument)[-1]
                if base.endswith(".exe"):
                    base = base[:-4]
                if base:
                    names.add(base)
    return names


def source_path(root, name):
    return root / os.fsdecode(name.encode("utf-8", errors="surrogateescape"))


def listed(root):
    output = subprocess.run(["git", "-c", "core.quotePath=false", "-C", str(root), "ls-files", "-z", "--cached", "--others",
                             "--exclude-standard"], capture_output=True, check=True).stdout.decode("utf-8", errors="surrogateescape")
    root_path = Path(root)
    return sorted(name for name in set(output.split("\0")) if name and source_path(root_path, name).is_file())


def folded_run_lines(lines, content_indent):
    paragraph = []
    for line in lines:
        text = line.lstrip(" ")
        if text.strip():
            indent = len(line) - len(text)
            if content_indent is None:
                content_indent = indent
            if indent == content_indent:
                paragraph.append(text)
                continue
        if paragraph:
            yield " ".join(paragraph)
            paragraph = []
        if text.strip():
            yield line
    if paragraph:
        yield " ".join(paragraph)


def workflow_condition_value(lines, start, indent, value):
    value = _HASH_COMMENT.split(value, 1)[0].strip()
    block = re.fullmatch(r"[|>](?:[1-9][+-]?|[+-][1-9]?)?", value) is not None
    explicit = _YAML_INDENT.search(value) if block else None
    content_indent = indent + int(explicit[0]) if explicit else None
    parts = [] if block else [value]
    end = start
    while end < len(lines):
        line = lines[end]
        text = line.lstrip()
        if text:
            if not block and text.startswith("#"):
                end += 1
                continue
            line_indent = len(line) - len(text)
            if line_indent <= indent or (content_indent is not None and line_indent < content_indent):
                break
            if block and content_indent is None:
                content_indent = line_indent
            parts.append(text if block else _HASH_COMMENT.split(text, 1)[0])
        end += 1
    value = ("\n" if block else " ").join(parts).strip()
    if not block and len(value) >= 2 and value[0] == value[-1] and value[0] in ("'", '"'):
        value = value[1:-1]
    return value, end


def workflow_condition_is_false(value):
    return re.fullmatch(r"false|\$\{\{\s*false\s*\}\}", value.strip(), re.IGNORECASE) is not None


def workflow_run_lines(content):
    parents = []
    step_key_indent = None
    step_number = 0
    block_indent = None
    folded = None
    content_indent = None
    run_scope = None
    run_lines = []
    disabled_jobs = set()
    disabled_steps = set()
    lines = content.splitlines()
    condition_end = 0
    for index, line in enumerate(lines):
        if index < condition_end:
            continue
        text = line.lstrip()
        indent = len(line) - len(text)
        if folded is not None:
            if not text or indent > block_indent:
                folded.append(line)
                continue
            run_lines.extend((run_scope, command) for command in folded_run_lines(folded, content_indent))
            folded = None
            block_indent = None
        if not text or text.startswith("#"):
            continue
        if block_indent is not None:
            if indent > block_indent:
                run_lines.append((run_scope, line))
                continue
            block_indent = None
        sequence = _YAML_SEQUENCE.match(text)
        while parents and (parents[-1][0] > indent or
                           (parents[-1][0] == indent and not (sequence and parents[-1][1] == "steps"))):
            parents.pop()
        path = [key for _, key in parents]
        step = len(path) == 3 and path[0] == "jobs" and path[2] == "steps"
        key_indent = indent
        if sequence:
            key_indent += sequence.end()
            text = text[sequence.end():]
            if step:
                step_key_indent = key_indent
                step_number += 1
        match = _YAML_KEY.match(text)
        if match is None:
            continue
        key, value = match[2], match[3] or ""
        if key == "steps" and len(path) == 2 and path[0] == "jobs":
            step_key_indent = None
        job_condition = len(path) == 2 and path[0] == "jobs"
        step_condition = step and key_indent == step_key_indent
        if key == "if" and (job_condition or step_condition):
            condition, condition_end = workflow_condition_value(lines, index + 1, key_indent, value)
            if workflow_condition_is_false(condition):
                if step_condition:
                    disabled_steps.add((path[1], step_number))
                else:
                    disabled_jobs.add(path[1])
        if step and key_indent == step_key_indent and key == "run":
            run_scope = path[1], step_number
            if value.startswith(("|", ">")):
                block_indent = key_indent
                if value.startswith(">"):
                    folded = []
                    explicit = _YAML_INDENT.search(value.split()[0])
                    content_indent = key_indent + int(explicit[0]) if explicit else None
            elif value:
                scalar = _YAML_SCALAR.fullmatch(value)
                if scalar is not None and scalar[1] is not None:
                    try:
                        value = _YAML_ESCAPE.sub(lambda match: _YAML_ESCAPES[match[1]] if len(match[1]) == 1
                                                 else chr(int(match[1][1:], 16)), scalar[1])
                    except (ValueError, KeyError):
                        continue
                elif scalar is not None:
                    value = scalar[2].replace("''", "'")
                elif value.startswith(("'", '"')):
                    continue
                run_lines.append((run_scope, value))
        parents.append((key_indent, key))
    if folded is not None:
        run_lines.extend((run_scope, command) for command in folded_run_lines(folded, content_indent))
    for scope, command in _join_run_continuations(run_lines):
        if scope[0] not in disabled_jobs and scope not in disabled_steps:
            yield command


def _ends_with_continuation(command):
    if not command.endswith("\\"):
        return False
    trailing = len(command) - len(command.rstrip("\\"))
    if trailing % 2 == 0 or command.count('"') % 2 or command.count("'") % 2:
        return False
    return re.search(r"(^|\s)#", command) is None


def _join_run_continuations(run_lines):
    pending = None
    for scope, command in run_lines:
        if pending is not None and pending[0] != scope:
            yield pending
            pending = None
        if pending is not None:
            command = pending[1].rstrip() + " " + command.strip()
        if _ends_with_continuation(command):
            pending = (scope, command[:-1])
        else:
            yield scope, command
            pending = None
    if pending is not None:
        yield pending


def workflow_commands(line):
    start = 0
    parts = []
    for match in _SHELL_BOUNDARY.finditer(line):
        if match.lastgroup is None:
            continue
        parts.append(line[start:match.start()])
        start = match.end()
        if match.lastgroup == "redirection":
            continue
        yield " ".join(parts)
        parts.clear()
        if match.lastgroup == "comment" and match.end() == len(line):
            return
    yield " ".join([*parts, line[start:]])


def workflow_script_invocations(line):
    for command in workflow_commands(line):
        command = re.sub(r"""'[^']*'|"(?:\\[\s\S]|[^"\\])*"|\\[\s\S]""",
                         lambda match: match[0] if match[0].startswith("'") else re.sub(
                             r"\\[\s\S]", lambda escape: "" if escape[0] == "\\\n" else escape[0], match[0]), command)
        if "python" not in command:
            continue
        try:
            lexer = shlex.shlex(command, posix=True)
            lexer.whitespace = " \t\n"
            lexer.whitespace_split = True
            lexer.commenters = ""
            arguments = iter(list(lexer))
        except ValueError:
            continue
        executable = next(arguments, "")
        while executable:
            wrapper = _PATH_SPLIT.split(executable)[-1]
            if _ENV_ASSIGN.match(executable) or executable in {"exec", "if", "then", "else", "do", "!", "{", "while", "until", "elif"}:
                executable = next(arguments, "")
            elif wrapper in {"env", "time", "timeout"}:
                option = next(arguments, "")
                while option.startswith("-"):
                    flag, equals, _ = option.partition("=")
                    if option == "--":
                        option = next(arguments, "")
                        break
                    if wrapper == "env" and flag in {"-u", "--unset", "-C", "--chdir"}:
                        if not equals:
                            next(arguments, None)
                    elif wrapper == "timeout" and flag in {"-k", "--kill-after", "-s", "--signal"}:
                        if not equals:
                            next(arguments, None)
                    elif not (wrapper == "env" and option in {"-i", "--ignore-environment"}
                              or wrapper == "time" and option == "-p"
                              or wrapper == "timeout" and option in {"--foreground", "--preserve-status", "-v", "--verbose"}):
                        option = ""
                        break
                    option = next(arguments, "")
                executable = next(arguments, "") if wrapper == "timeout" and option else option
            else:
                break
        if not re.fullmatch(r"python(?:3(?:\.\d+)?)?(?:\.exe)?", _PATH_SPLIT.split(executable)[-1]):
            continue
        for argument in arguments:
            if argument in {"-X", "-W", "--check-hash-based-pycs"}:
                next(arguments, None)
                continue
            if argument == "-m":
                runner = next(arguments, None)
                if runner not in {"unittest", "pytest"}:
                    break
                flags = ({"-f", "--failfast", "-c", "--catch", "-b", "--buffer", "--locals"} if runner == "unittest"
                         else {"-x", "--exitfirst", "-s", "--disable-warnings"})
                operands = ({"--durations"} if runner == "unittest"
                            else {"--ignore", "--ignore-glob", "-c", "--rootdir", "--maxfail", "--tb", "--capture",
                                  "--color", "-o", "--override-ini"})
                paths = []
                filters = []
                positional = False
                for token in arguments:
                    option, equals, value = token.partition("=")
                    if not positional and token == "--":
                        positional = True
                        continue
                    if not positional and token.startswith("-k"):
                        value = next(arguments, None) if token == "-k" else token[2:].removeprefix("=")
                        if value is None:
                            break
                        filters.extend(["-k", value])
                        continue
                    if not positional and (token in flags | {"--quiet", "--verbose"}
                                           or re.fullmatch(r"-[qvfcb]+" if runner == "unittest" else r"-[qvxs]+", token)):
                        continue
                    if not positional and option in operands:
                        if not equals and next(arguments, None) is None:
                            break
                        continue
                    path, *selectors = token.split("::") if runner == "pytest" else [token]
                    if not SCRIPT.fullmatch(path):
                        break
                    paths.append([path.removeprefix("./"), *([".".join(selectors)] if selectors else [])])
                else:
                    for path in paths:
                        yield ["-m", runner, *path, *filters]
                break
            if re.fullmatch(r"-[bBdEiIOPqRsSuvx]+|-[WX].+|--", argument):
                continue
            if SCRIPT.fullmatch(argument):
                yield [argument.removeprefix("./"), *(arg for arg in arguments if not SCRIPT.fullmatch(arg))]
            break


def disabled_properties(command, arguments):
    if command == "set_tests_properties" and "PROPERTIES" in arguments:
        properties = arguments.index("PROPERTIES")
        values = arguments[properties + 1:]
        for key, value in zip(values[::2], values[1::2]):
            if key == "DISABLED":
                yield arguments[:properties], "replace", value
    elif command == "set_property" and arguments[:1] == ["TEST"] and "PROPERTY" in arguments:
        properties = arguments.index("PROPERTY")
        names = arguments[1:properties]
        if "DIRECTORY" in names or arguments[properties + 1:properties + 2] != ["DISABLED"]:
            return
        mode = "string" if "APPEND_STRING" in names else "append" if "APPEND" in names else "replace"
        yield [name for name in names if name not in {"APPEND", "APPEND_STRING"}], mode, ";".join(arguments[properties + 2:])


def disabled_value(current, mode, value):
    if "${" in value or "$<" in value:
        return None, False
    if mode == "replace":
        return value, is_disabled(value)
    if not value:
        return current
    raw, _ = current
    if raw is None:
        return None, False
    if mode == "string":
        updated = raw + value
    else:
        updated = raw + ";" + value if raw else value
    return updated, is_disabled(updated)


def is_disabled(value):
    return value is not None and value.upper() in ("1", "ON", "YES", "TRUE", "Y")


def loop_binding(arguments):
    variable, items = arguments[0], arguments[1:]
    if items[:2] == ["IN", "ITEMS"]:
        items = items[2:]
    elif items[:1] in (["IN"], ["RANGE"]):
        return variable, None
    if any("${" in item or item in ("LISTS", "ZIP_LISTS", "ITEMS") for item in items):
        return variable, None
    return variable, items


def expanded(arguments, bindings, assigned):
    if any(items == [] for _, items in bindings):
        return
    literal = {variable: items for variable, items in dict(bindings).items() if items is not None and variable not in assigned}
    for values in itertools.product(*literal.values()):
        result = arguments
        for variable, value in zip(literal, values):
            result = [argument.replace(f"${{{variable}}}", value) for argument in result]
        yield result


def run_scripts(root, files, invocations=None):
    run = set()
    root_path = Path(root)
    for name in files:
        if name.endswith("CMakeLists.txt") or name.endswith(".cmake"):
            content = source_path(root_path, name).read_text(encoding="utf-8", errors="replace")
            tests = []
            scopes = []
            loops = {}
            assigned = set(ASSIGNED_VARIABLE.findall(content))
            for index, (command, arguments) in enumerate(commands(content)):
                bindings = [loops[start] for start, _, _ in scopes if start in loops]
                if command in SCOPE_START:
                    scopes.append((index, index, command))
                    if command == "foreach" and arguments:
                        loops[index] = loop_binding(arguments)
                elif command.removeprefix("end") in SCOPE_START:
                    if scopes:
                        scopes.pop()
                elif command in {"else", "elseif"}:
                    if scopes:
                        scopes[-1] = (scopes[-1][0], index, scopes[-1][2])
                elif command == "add_test" and arguments:
                    if arguments and arguments[0] == "NAME":
                        if "COMMAND" not in arguments[2:]:
                            continue
                        test_name = arguments[1]
                        start = arguments.index("COMMAND", 2) + 1
                        end = next((index for index in range(start, len(arguments))
                                    if arguments[index] in ("CONFIGURATIONS", "WORKING_DIRECTORY", "COMMAND_EXPAND_LISTS", "BUILD_DEPENDS")), len(arguments))
                        arguments = arguments[start:end]
                    else:
                        test_name = arguments[0]
                        arguments = arguments[1:]
                    tests.extend([name, command_line, ("", False), scopes[:]]
                                 for name, *command_line in expanded([test_name, *arguments], bindings, assigned))
                elif command in {"set_tests_properties", "set_property"}:
                    for names, mode, value in itertools.chain.from_iterable(
                            disabled_properties(command, line) for line in expanded(arguments, bindings, assigned)):
                        for test in tests:
                            if test[0] in names:
                                exclusive = False
                                for left, right in zip(test[3], scopes):
                                    if left[0] != right[0] or left[2] in {"foreach", "while", "function", "macro"}:
                                        break
                                    if left[1] != right[1]:
                                        exclusive = True
                                        break
                                if exclusive:
                                    continue
                                updated = disabled_value(test[2], mode, value)
                                if test[3][:len(scopes)] == scopes:
                                    test[2] = updated
                                elif updated != test[2]:
                                    test[2] = None, test[2][1] and updated[1]
            if tests:
                variables = dict(SET_VARIABLE.findall(content)) if invocations is not None else None
                for _, arguments, value, _ in tests:
                    if not value[1]:
                        run.update(argument.rpartition("}")[2].lstrip("/") for argument in arguments)
                        if invocations is not None:
                            invocations.append([VARIABLE.sub(lambda match: variables.get(match.group(1), match.group()), argument)
                                                .rpartition("}")[2].lstrip("/") for argument in arguments])
        elif name.startswith(".github/workflows/") and name.endswith((".yml", ".yaml")):
            for line in workflow_run_lines(source_path(root_path, name).read_text(encoding="utf-8", errors="replace")):
                for invocation in workflow_script_invocations(line):
                    run.add(next(argument for argument in invocation if SCRIPT.fullmatch(argument)))
                    if invocations is not None:
                        invocations.append(invocation)
    return {name for name in run if SCRIPT.fullmatch(name)}


def unittest_classes(path):
    source = path.read_text(encoding="utf-8", errors="replace")
    module = ast.parse(source)
    classes = {node.name: node for node in module.body if isinstance(node, ast.ClassDef)}

    def lineage(name, seen):
        found = {name}
        for base in classes[name].bases:
            base = base.attr if isinstance(base, ast.Attribute) else getattr(base, "id", None)
            if base in classes and base not in seen:
                found |= lineage(base, seen | {base})
            elif base:
                found.add(base)
        return found

    def known_base(base):
        if isinstance(base, ast.Name):
            return base.id in classes or base.id == "object"
        return (isinstance(base, ast.Attribute) and isinstance(base.value, ast.Name)
                and base.value.id == "unittest" and base.attr in {"TestCase", "IsolatedAsyncioTestCase"})

    def known_class_decorator(decorator):
        return (isinstance(decorator, ast.Call) and isinstance(decorator.func, ast.Attribute)
                and isinstance(decorator.func.value, ast.Name) and decorator.func.value.id == "unittest"
                and decorator.func.attr in {"skip", "skipIf", "skipUnless"})

    def known_class_keyword(keyword):
        value = keyword.value
        if keyword.arg != "metaclass" or not isinstance(value, ast.Name) or value.id != "type":
            return False
        if any(isinstance(node, ast.ImportFrom) and any(alias.name == "*" for alias in node.names)
               for node in ast.walk(module)):
            return False
        symbol = symtable.symtable(source, str(path), "exec").lookup("type")
        return not (symbol.is_assigned() or symbol.is_imported() or symbol.is_declared_global())

    def unresolved_class_setup(node):
        return (any(not known_class_decorator(decorator) for decorator in node.decorator_list)
                or any(not known_class_keyword(keyword) for keyword in node.keywords))

    def unittest_bindings(body):
        pending = list(body)
        while pending:
            item = pending.pop()
            if isinstance(item, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef)):
                name = item.name
            elif isinstance(item, ast.Name) and isinstance(item.ctx, ast.Store):
                name = item.id
            elif isinstance(item, ast.alias):
                name = item.asname or item.name
            else:
                if isinstance(item, (ast.Assign, ast.AnnAssign, ast.NamedExpr)):
                    targets = item.targets if isinstance(item, ast.Assign) else [item.target]
                    if all(isinstance(target, ast.Name) for target in targets):
                        value = item.value
                        if isinstance(value, ast.UnaryOp):
                            if isinstance(value.op, ast.Not):
                                pending.append(value.operand)
                                continue
                            if isinstance(value.op, (ast.UAdd, ast.USub)):
                                value = value.operand
                        if value is None or isinstance(value, (ast.Constant, ast.List, ast.Tuple, ast.Dict, ast.Set,
                                                               ast.ListComp, ast.SetComp, ast.DictComp, ast.GeneratorExp)):
                            continue
                if not isinstance(item, (ast.Import, ast.Lambda, ast.ListComp, ast.SetComp, ast.DictComp, ast.GeneratorExp)):
                    pending.extend(ast.iter_child_nodes(item))
                continue
            if name.startswith("test") or name == "__init_subclass__":
                yield name

    suites = {}
    for name in classes:
        bases = lineage(name, {name})
        if not any(base.endswith("TestCase") for base in bases):
            continue
        ancestors = [classes[base] for base in bases & classes.keys()]
        bindings = {ancestor.name: set(unittest_bindings(ancestor.body)) for ancestor in ancestors}
        if any(unresolved_class_setup(ancestor)
               or (ancestor.name != name and "__init_subclass__" in bindings[ancestor.name])
               for ancestor in ancestors):
            suites[name] = None
            continue
        methods = {method for names in bindings.values() for method in names if method != "__init_subclass__"}
        if methods:
            unresolved = any(not known_base(parent) for ancestor in ancestors for parent in ancestor.bases)
            suites[name] = None if unresolved else methods
    return suites


def _unselected_classes_from(root, files, invocations):
    selections = defaultdict(list)
    for arguments in invocations:
        for index, argument in enumerate(arguments):
            if SCRIPT.fullmatch(argument):
                runner = next((module for flag, module in zip(arguments[:index], arguments[1:index]) if flag == "-m"), None)
                selections[argument].append((runner,
                    list(itertools.takewhile(lambda token: token not in {"&&", "||", ";", "|"}, arguments[index + 1:]))))
    by_base = defaultdict(list)
    for path, found in selections.items():
        by_base[path.rpartition("/")[2]].append((path, found))
    root_path = Path(root)
    unselected = {}
    for name in files:
        base = name.rpartition("/")[2]
        if not _TEST_SCRIPT_NAME.match(base):
            continue
        candidates = by_base.get(base)
        if not candidates:
            continue
        runs = [(path, runner, names) for path, found in candidates if name == path or name.endswith("/" + path)
                for runner, names in found]
        if not runs:
            continue
        classes = unittest_classes(source_path(root_path, name))
        selected = set()
        for path, runner, names in runs:
            arguments = iter(names)
            selectors = []
            filters = []
            for argument in arguments:
                if argument == "-k":
                    filters.append(next(arguments, ""))
                else:
                    selectors.append(argument)
            scoped = any(argument.partition(".")[0] in classes for argument in selectors)
            if filters:
                if runner == "pytest":
                    keyword = filters[-1].strip().lower()
                    if keyword and (not re.fullmatch(r"\w+", keyword) or keyword in {"and", "or", "not"}):
                        continue
                    for cls, methods in classes.items():
                        class_match = not keyword or keyword in base.lower() or keyword in cls.lower()
                        if (not scoped or cls in selectors) and class_match:
                            selected.add(cls)
                        for method in methods or ():
                            selector = f"{cls}.{method}"
                            if (not scoped or cls in selectors or selector in selectors) and (
                                    class_match or keyword in method.lower()):
                                selected.add(selector)
                    continue
                filters = [pattern if "*" in pattern else f"*{pattern}*" for pattern in filters]
                module = path.removesuffix(".py").replace("/", ".") if runner == "unittest" else "__main__"
                for cls, methods in classes.items():
                    if (not scoped or cls in selectors) and any(
                            pattern.endswith("*") and fnmatch.fnmatchcase(f"{module}.{cls}.", pattern) for pattern in filters):
                        selected.add(cls)
                    for method in methods or ():
                        selector = f"{cls}.{method}"
                        if selector in selectors or (not scoped or cls in selectors) and any(
                                fnmatch.fnmatchcase(f"{module}.{selector}", pattern) for pattern in filters):
                            selected.add(selector)
            elif not scoped:
                selected.update(classes)
            else:
                selected.update(selectors)
        if missing := [cls for cls, methods in classes.items() if cls not in selected
                       and not (methods and all(f"{cls}.{method}" in selected for method in methods))]:
            unselected[name] = missing
    return unselected


def unselected_classes(root):
    files = listed(root)
    invocations = []
    run_scripts(root, files, invocations)
    return _unselected_classes_from(root, files, invocations)


def _unrun_scripts_from(files, run):
    run_by_base = defaultdict(list)
    for path in run:
        run_by_base[path.rpartition("/")[2]].append(path)
    scripts = [name for name in files if _TEST_SCRIPT_NAME.match(name.rpartition("/")[2])]
    unrun = []
    for name in scripts:
        paths = run_by_base.get(name.rpartition("/")[2])
        if not paths or not any(name == path or name.endswith("/" + path) for path in paths):
            unrun.append(name)
    return scripts, unrun


def unrun_scripts(root):
    files = listed(root)
    run = run_scripts(root, files)
    return _unrun_scripts_from(files, run)


_DEFAULT_UNRUN_SCRIPTS = unrun_scripts
_DEFAULT_UNSELECTED_CLASSES = unselected_classes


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


def emit_stdout(*values, sep=" ", end="\n"):
    write_stdout(sep.join(str(value) for value in values) + end)


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="fail when a test executable is built that no ctest test runs, or a library source that defines exports is never compiled")
    parser.add_argument("build", type=Path, nargs="?", default=Path("build"), help="configured build directory")
    output = parser.add_mutually_exclusive_group()
    output.add_argument("--json", action="store_true", help="emit registration audit results as JSON")
    output.add_argument("--list", action="store_true", help="print every test executable and whether ctest runs it")
    parser.add_argument("--scripts", action="store_true", help="instead check that an add_test or a workflow runs every test_*.py of the source tree, "
                                                                "and every test class of a script that is only run class by class")
    args = parser.parse_args(argv)
    if args.scripts:
        try:
            root = Path(__file__).resolve().parents[1]
            if unrun_scripts is _DEFAULT_UNRUN_SCRIPTS and unselected_classes is _DEFAULT_UNSELECTED_CLASSES:
                files = listed(root)
                invocations = []
                run = run_scripts(root, files, invocations)
                scripts, unrun = _unrun_scripts_from(files, run)
                unselected = _unselected_classes_from(root, files, invocations)
            else:
                scripts, unrun = unrun_scripts(root)
                unselected = unselected_classes(root)
        except (OSError, RuntimeError, ValueError, subprocess.CalledProcessError) as error:
            parser.error(f"--scripts reads the source tree from git, so run it in a git checkout: {error}")
        if args.json:
            emit_stdout(json.dumps({"mode": "scripts", "tests": scripts, "unregistered": unrun, "unselected": unselected,
                              "registered": sorted(set(scripts) - set(unrun))}, sort_keys=True))
            return int(bool(unrun or unselected))
        for name in unrun:
            emit_stdout(f"error: {name} is a test script that no add_test or workflow runs")
        for name, classes in unselected.items():
            emit_stdout(f"error: {name} runs only some of its test classes; never run: {', '.join(classes)}")
        if unrun:
            emit_stdout(f"{len(unrun)} test script(s) would never run: register each with add_test, or run it from a workflow")
        if unselected:
            emit_stdout(f"{len(unselected)} test script(s) leave test classes unrun: name each class in an add_test, or run the whole script")
        if unrun or unselected:
            return 1
        emit_stdout(f"{len(scripts)} test script(s), each run by an add_test or a workflow")
        return 0
    try:
        every = sorted(built(args.build))
        run = registered(args.build)
        skipped = skipped_libraries(args.build)
        source = source_directory(args.build) if skipped is not None else None
        unbuilt = None if skipped is None else unbuilt_exports(source, compiled(args.build), skipped)
        displaced = [] if skipped is None else displaced_exports(source)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.error(str(error))
    if args.list:
        for name in every:
            emit_stdout(f"{'run' if name in run else 'NOT RUN'}  {name}")
        return 0
    unrun = sorted(set(every) - run)
    stale = sorted(KNOWN_UNRUN & run)
    fresh = sorted(set(unrun) - KNOWN_UNRUN)
    if args.json:
        emit_stdout(json.dumps({"mode": "executables", "tests": every, "registered": sorted(set(every) & run),
                          "unregistered": unrun, "known_unrun": sorted(set(unrun) & KNOWN_UNRUN),
                          "stale_exceptions": stale, "new_unregistered": fresh,
                          "unbuilt_exports": None if unbuilt is None else [path.as_posix() for path in unbuilt],
                          "displaced_exports": [[path.as_posix(), name, other.as_posix()] for path, name, other in displaced]}, sort_keys=True))
        return int(not every or bool(stale or fresh or unbuilt or displaced))
    if not every:
        emit_stdout(f"no test executables found under {args.build}; is it configured with -DBUILD_TESTING=ON?")
        return 1
    for name in sorted(set(unrun) & KNOWN_UNRUN):
        emit_stdout(f"note: {name} is built and not run, as recorded")
    for name in sorted(skipped or ()):
        emit_stdout(f"note: {name} is not built in this ASan/TSan configuration")
    for name in stale:
        emit_stdout(f"error: {name} is run by ctest now; remove it from KNOWN_UNRUN")
    for name in fresh:
        emit_stdout(f"error: {name} is built but no ctest test runs it")
    if fresh:
        emit_stdout(f"{len(fresh)} test executable(s) would never run: ctest reports a full pass over what it knows, so a test nobody registered is invisible in CI")
    for path in unbuilt or []:
        emit_stdout(f"error: {path.as_posix()} defines APS5_VABI functions but no target compiles it")
    if unbuilt:
        emit_stdout(f"{len(unbuilt)} library source(s) are never built: their exports are counted but never exported; list each in its library's add_library or target_sources")
    for path, name, other in displaced:
        emit_stdout(f"error: {path.as_posix()} exports {name}, which {other.as_posix()} defines: the assembler drops the alias, so move the APS5_EXPORT there")
    if stale or fresh or unbuilt or displaced:
        return 1
    emit_stdout(f"{len(every)} test executable(s), {len(unrun)} built and not run as recorded, none new")
    if unbuilt is None:
        emit_stdout("the core/libs/prx libraries are not part of this build; library sources were not checked")
    else:
        emit_stdout("every core/libs/prx source that defines an APS5_VABI function is compiled")
    return 0


if __name__ == "__main__":
    sys.exit(main())
