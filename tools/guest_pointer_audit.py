import argparse
import bisect
import errno
import functools
import json
import os
import re
import sys
from collections import Counter
from pathlib import Path

import progress

ROOT = Path(__file__).resolve().parent.parent
PRX = ROOT / "core" / "libs" / "prx"
SAFE = {"GuestCopyIn_nid_no_patch": (0, 1), "GuestCopyOut_nid_no_patch": (0, 1), "CopyGuestString_nid_no_patch": (0,),
        "CopyGuestPath_nid_no_patch": (0,), "CopyGuestEnvironment_nid_no_patch": (0,),
        "ReadGuest": (0, 1), "WriteGuest": (0, 1), "ReadGuestBytes": (0, 1), "WriteGuestBytes": (0, 1)}
UNEVALUATED = ("sizeof", "alignof", "decltype", "noexcept")
ADDRESS_ONLY = {"FreeTypeIsRegisteredBitmap_nid_no_patch": (0,)}
RAW_CALLS = {
    "memcpy": (0, 1), "memmove": (0, 1), "memset": (0,), "memcmp": (0, 1), "memchr": (0,),
    "strcpy": (0, 1), "strncpy": (0, 1), "strlen": (0,), "strnlen": (0,), "strcmp": (0, 1), "strncmp": (0, 1),
    "strcat": (0, 1), "strncat": (0, 1), "strchr": (0,), "strrchr": (0,), "strstr": (0, 1), "strpbrk": (0, 1),
    "strspn": (0, 1), "strcspn": (0, 1), "strtoll": (0, 1),
    "snprintf": (0, 2), "sprintf": (0, 1), "copy": (0, 1, 2), "copy_n": (0, 2), "fill": (0, 1), "fill_n": (0,),
}
PARAMETER = re.compile(r"([A-Za-z_][\w:<>,\s]*?(?:[*&]+\s*(?:(?:const|volatile|__restrict__|__restrict|restrict)\b\s*)*)+)\s*(\w+)\s*$")
ARRAY_PARAMETER = re.compile(r"[A-Za-z_][\w:<>,\s*]*[\s*](\w+)\s*\[[^\]]*\]$")
RAW_CALL = re.compile(rf"\b(?:std::|::)?({'|'.join(RAW_CALLS)})\s*\(")
QUIET_CALL = re.compile(rf"\b({'|'.join((*SAFE, *UNEVALUATED))})\s*\(")
CAST = re.compile(r"^(?:\(\s*[\w\s:*<>]+\)(?=\s*\S)|(?:reinterpret|static|const)_cast\s*<[^>]*>|\()\s*")
CAST_TYPE = r"<(?:[^<>]|<(?:[^<>]|<[^<>]*>)*>)*>"

_SAFE_CALL = re.compile(rf"\b({'|'.join(SAFE)})\s*\(")
_UNEVALUATED_CALL = re.compile(rf"\b({'|'.join(UNEVALUATED)})\s*\(")
_ANON_NAMESPACE_AT = re.compile(r"namespace\s*\{")
_DEFINITION_PATTERN = r"\bAPS5_VABI\s+(\w+)\s*\([^;{]*\)\s*(?:noexcept\s*)?(?:try\s*)?\{"
_DEFINITION_AT = re.compile(r"APS5_VABI\s+(\w+)\s*\([^;{]*\)\s*(?:noexcept\s*)?(?:try\s*)?\{")
_WORD_CHAR = re.compile(r"\w")
_STATIC_KEYWORD = re.compile(r"\bstatic\b")
_IDENTIFIER = re.compile(r"\w+")
_LEADING_NAME = re.compile(r"\(?\s*(\w+)\b")
_OPERAND = rf"(?<![.>:])(?:\b(?:reinterpret|static|const)_cast\s*{CAST_TYPE}\s*\(\s*(?P<cast>\w+)\s*\)|\b(?P<direct>\w+)\b)"
_ACCESS_PATTERNS = (
    ("member", re.compile(rf"{_OPERAND}\s*->")),
    ("index", re.compile(rf"{_OPERAND}\s*\[")),
    ("dereference", re.compile(rf"(?:^|[=(),;{{}}!&|?:+\-<>\[*/%^~]|\breturn|\belse|\bdo)\s*\*\s*{_OPERAND}(?!\s*(?:->|\[))")),
)
_SIMPLE_ACCESS_PATTERNS = (
    ("member", "->", re.compile(r"(?<![.>:])\b(?P<direct>\w+)\b\s*->")),
    ("index", "[", re.compile(r"(?<![.>:])\b(?P<direct>\w+)\b\s*\[")),
    ("dereference", "*", re.compile(r"(?:^|[=(),;{}!&|?:+\-<>\[*/%^~]|\breturn|\belse|\bdo)\s*\*\s*(?<![.>:])\b(?P<direct>\w+)\b(?!\s*(?:->|\[))")),
)
_DEREF_PATTERN = _ACCESS_PATTERNS[2][1]
_SIMPLE_DEREF_PATTERN = _SIMPLE_ACCESS_PATTERNS[2][2]
_NON_CODE_TRIGGER = re.compile(r'//|/\*|"|\'')
_RAW_BODY = re.compile(r'"(?P<delimiter>[^\s()\\]{0,16})\([\s\S]*?\)(?P=delimiter)"')
_STRING_BODY = re.compile(r'"(?:\\[\s\S]|[^"\\])*"')
_CHAR_BODY = re.compile(r"'(?:\\[\s\S]|[^'\\])*'")
_CODE_TOKEN = re.compile(r"(?:[0-9]|\.[0-9])[A-Za-z0-9_.']*|[A-Za-z_][A-Za-z0-9_]*|\S")
_PRE_TOKEN_CHARS = frozenset("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.'")
_STRING_PREFIXES = frozenset(("u8", "u", "U", "L"))
_RAW_PREFIXES = frozenset(("R", "u8R", "uR", "UR", "LR"))
_HELPER_NAME = re.compile(rf"\b(\w+)(?=(\s*(?:{CAST_TYPE.replace('[^<>]', '[^<>;{}]')}\s*)?)\()")
_TEMPLATE_ARGUMENTS = re.compile(rf"\b[A-Za-z_]\w*\s*{CAST_TYPE.replace('[^<>]', '[^<>;{}()|]')}(?=\s*(?:[({{]|::))")
_LOGICAL_AND = re.compile(r"&&(?!\s*(?:[,>]|\.\.\.))")
_ADDRESS_OF = re.compile(r"(?:[(,?:]|\*\s*\))\s*&\s*(?:\w+\s*::\s*)*$")
_HELPER_BODY = re.compile(r"\s*(?:const\s*)?(?:noexcept\s*)?(?:->\s*[\w:<>*&\s]+?)?\{")
_PROTOTYPE_END = re.compile(r"\s*(?:const\s*)?(?:noexcept\s*)?(?:->\s*[\w:<>*&\s]+?)?;")
_DEFAULT_ARGUMENT = re.compile(r"(?<![=!<>])=(?!=)")
_SCOPE_EDGE = re.compile(r"[{};]")
_SCOPE_HEAD = re.compile(r"\b(?:namespace|class|struct|union|extern)\b[^()\[\]]*$")
_ACCESS_LABEL = re.compile(r"\b(?:public|protected|private)\s*:(?!:)")
_DECLARATION_EXTRAS = re.compile(rf"^[ \t]*#.*$|\[\[[^\]]*\]\]|\b(?:alignas|decltype|sizeof|__attribute__|__declspec)\s*\((?:[^()]|\([^()]*\))*\)|->\s*(?:class|struct|union)\b|\btemplate\s*{CAST_TYPE}", re.MULTILINE)
_SAFE_FIELD_TAIL = re.compile(r"\s*\w+(?:\s*\.\s*\w+)*\s*\)*$")
_SAFE_NULL_COMPARE_LEFT = re.compile(r"\b(?:nullptr|NULL|0)\s*(?:==|!=)\s*$")
_SAFE_NULL_COMPARE_RIGHT = re.compile(r"^\s*(?:==|!=)\s*(?:nullptr|NULL|0)\b")
_SAFE_BOOL_BEFORE = re.compile(r"(?:!|&&|\|\||\bif\s*\(\s*!?\s*|\bwhile\s*\(\s*!?\s*)$")
_SAFE_BOOL_AFTER = re.compile(r"^\s*(?:\)|&&|\|\||;)")
_CAST_ONLY = re.compile(r"^(?:\(\s*[\w\s:*<>]+\)(?=\s*\S)|(?:reinterpret|static|const)_cast\s*" + CAST_TYPE + r")\s*")
_MACRO_NAME = re.compile(r"^[ \t]*#[ \t]*define[ \t]+([A-Za-z_]\w*)", re.MULTILINE)
_MEMBER_TEMPLATE = re.compile(r"(?:\.|->|::)\s*template\s*$")
_QUALIFIED_KEYWORDS = frozenset((
    "alignas alignof and and_eq asm auto bitand bitor bool break case catch char char8_t char16_t char32_t class compl "
    "concept const consteval constexpr constinit const_cast continue co_await co_return co_yield decltype default delete do "
    "double dynamic_cast else enum explicit export extern false float for friend goto if inline int long mutable namespace new "
    "noexcept not not_eq nullptr operator or or_eq private protected public register reinterpret_cast requires return short "
    "signed sizeof static static_assert static_cast struct switch template this thread_local throw true try typedef typeid "
    "typename union unsigned using virtual void volatile wchar_t while xor xor_eq"
).split())


def _qualified_name(before):
    if not before.endswith("::"):
        return False
    prefix = before[:-2].rstrip()
    if not prefix:
        return False
    if prefix[-1] in ">)]":
        return True
    if not (prefix[-1].isalnum() or prefix[-1] == "_"):
        return False
    word = _IDENTIFIER.findall(prefix)
    return bool(word) and word[-1] not in _QUALIFIED_KEYWORDS
_PARAM_NAME = re.compile(r"(\w+)\s*(?:=[^,]*)?$")
_UNSAFE_OFFSET = re.compile(r"[\[\]*?:,=;{}]|\+\+|--|->")
_WORD_BOUNDARY_CACHE = {}
_NOT_HELPERS = frozenset(("if", "for", "while", "switch", "catch", "return", "constexpr", "requires", *SAFE, *UNEVALUATED, *RAW_CALLS))
HELPER_KIND = "helper call"


def split_top_level(text, angles=True):
    opening, closing_brackets = ("(<[{", ")>]}") if angles else ("([{", ")]}")
    parts, depth, start = [], 0, 0
    for index, character in enumerate(text):
        if character in opening:
            depth += 1
        elif character in closing_brackets:
            depth -= 1
        elif character == "," and depth == 0:
            parts.append((start, text[start:index]))
            start = index + 1
    parts.append((start, text[start:]))
    return parts


def closing(text, open_paren):
    depth = 0
    for index in range(open_paren, len(text)):
        if text[index] == "(":
            depth += 1
        elif text[index] == ")":
            depth -= 1
            if depth == 0:
                return index
    return len(text) - 1


def pointer_parameters(signature):
    if "*" not in signature and "[" not in signature:
        return []
    names = []
    for _, part in split_top_level(signature):
        part = part.split("=")[0].strip()
        if "(" in part or "&" in part:
            continue
        if array := ARRAY_PARAMETER.match(part):
            names.append(array.group(1))
            continue
        match = PARAMETER.match(part)
        if match and "*" in match.group(1):
            names.append(match.group(2))
    return names


def quiet(body, safe=True):
    if "sizeof" not in body and "alignof" not in body and "decltype" not in body and "noexcept" not in body and (not safe or "Guest" not in body):
        return body
    pattern = QUIET_CALL if safe else _UNEVALUATED_CALL
    first = pattern.search(body)
    if first is None:
        return body
    blanked = list(body)
    for match in pattern.finditer(body, first.start()):
        name = match.group(1)
        open_paren = match.end() - 1
        end = closing(body, open_paren)
        spans = [(open_paren + 1, end)]
        if safe and name in SAFE:
            arguments = split_top_level(body[open_paren + 1:end], angles=False)
            spans = [(open_paren + 1 + offset, open_paren + 1 + offset + len(text))
                     for position, (offset, text) in enumerate(arguments) if position in SAFE[name]]
        for start, stop in spans:
            for index in range(start, stop):
                if blanked[index] != "\n":
                    blanked[index] = " "
    return "".join(blanked)


def _argument_names(argument):
    argument = argument.strip()
    found = set()
    while True:
        match = _LEADING_NAME.match(argument)
        if match is not None:
            found.add(match.group(1))
        stripped = CAST.sub("", argument, count=1)
        if stripped == argument:
            return found
        argument = stripped


def _scan_pattern_for_names(body, kind, pattern, names, found_by_name):
    pos = 0
    while True:
        match = pattern.search(body, pos)
        if match is None:
            break
        cast_name = match.group("cast")
        matched_name = cast_name if cast_name is not None else match.group("direct")
        if matched_name in names:
            found_by_name[matched_name].append((match.end() - 1, kind))
        if cast_name is not None:
            inner = body[match.start():match.start("cast")]
            if kind == "member":
                nested = "->" in inner
            elif kind == "index":
                nested = "[" in inner
            else:
                angle = inner.find("<")
                nested = angle != -1 and "*" in inner[angle:]
            pos = match.start() + 1 if nested else match.end()
        elif kind == "dereference" and matched_name == "return":
            pos = match.start("direct")
        else:
            pos = match.end()


def _scan_simple_pattern_for_names(body, kind, pattern, names, found_by_name):
    if kind != "dereference":
        for match in pattern.finditer(body):
            matched_name = match.group(1)
            if matched_name in names:
                found_by_name[matched_name].append((match.end() - 1, kind))
        return
    pos = 0
    while True:
        match = pattern.search(body, pos)
        if match is None:
            break
        matched_name = match.group(1)
        if matched_name in names:
            found_by_name[matched_name].append((match.end() - 1, kind))
        pos = match.start(1) if matched_name == "return" else match.end()


def _all_accesses(body, names):
    found_by_name = {name: [] for name in names}
    if "_cast" in body:
        for (kind, pattern), (_, needle, _) in zip(_ACCESS_PATTERNS, _SIMPLE_ACCESS_PATTERNS):
            if needle in body:
                _scan_pattern_for_names(body, kind, pattern, names, found_by_name)
    else:
        for kind, needle, pattern in _SIMPLE_ACCESS_PATTERNS:
            if needle in body:
                _scan_simple_pattern_for_names(body, kind, pattern, names, found_by_name)
    if "(" in body:
        for match in RAW_CALL.finditer(body):
            open_paren = match.end() - 1
            arguments = split_top_level(body[open_paren + 1:closing(body, open_paren)], angles=False)
            for position in RAW_CALLS[match.group(1)]:
                if position < len(arguments):
                    offset, argument = arguments[position]
                    matched = _argument_names(argument) & names
                    if matched:
                        hit_pos = open_paren + 1 + offset
                        for name in matched:
                            found_by_name[name].append((hit_pos, "library call"))
    return found_by_name


def _strip_leading_casts(argument):
    argument = argument.strip()
    while True:
        stripped = CAST.sub("", argument, count=1).lstrip()
        if stripped == argument:
            return argument
        argument = stripped


def _addressed_access(argument, name, index, kind):
    word = re.escape(name)
    operand = rf"(?:{word}|(?:reinterpret|static|const)_cast\s*{CAST_TYPE}\s*\(\s*{word}\s*\)|\(\s*[\w\s:*<>]+\)\s*{word})"
    endings = {
        "member": rf"\(*\s*{operand}\s*\)*\s*->",
        "index": rf"\(*\s*{operand}\s*\)*\s*\[",
        "dereference": rf"\(*\s*\*\s*{operand}",
    }
    before = argument[:index + 1]
    starts = [0]
    starts.extend(position + 1 for position, character in enumerate(before)
                  if character == "?" or (character == ":" and
                                            (position == 0 or before[position - 1] != ":") and
                                            (position + 1 == len(before) or before[position + 1] != ":")))
    for start in reversed(starts):
        prefix = _strip_leading_casts(before[start:])
        if not prefix.startswith("&"):
            continue
        if re.fullmatch(endings.get(kind, r"(?!)") + r"\s*", prefix[1:].lstrip()) is not None:
            return True
    return False


def _whole_member_operand(call, position, argument, name):
    if call in {"WriteGuest", "WriteGuestBytes"} and position != 0:
        return False
    argument = argument.strip()
    word = re.escape(name)
    operand = rf"(?:{word}|(?:reinterpret|static|const)_cast\s*{CAST_TYPE}\s*\(\s*{word}\s*\)|\(\s*[\w\s:*<>]+\)\s*{word})"
    member = rf"(?:->|\.)\s*\w+"
    return re.fullmatch(rf"{operand}\s*{member}(?:\s*{member})*\s*\)*", argument) is not None


def _all_checked_argument_accesses(body, names):
    found_by_name = {name: [] for name in names}
    for match in _SAFE_CALL.finditer(body):
        open_paren = match.end() - 1
        arguments = split_top_level(body[open_paren + 1:closing(body, open_paren)], angles=False)
        for position in SAFE[match.group(1)]:
            if position < len(arguments):
                offset, argument = arguments[position]
                active = {name for name in names if name in argument}
                if not active:
                    continue
                cleaned = quiet(argument)
                per_arg = _all_accesses(cleaned, active)
                base = open_paren + 1 + offset
                call = match.group(1)
                for name, hits in per_arg.items():
                    found_by_name[name].extend((base + index, kind) for index, kind in hits
                                               if not _addressed_access(cleaned, name, index, kind)
                                               and not (kind == "member" and _whole_member_operand(call, position, cleaned, name)))
    return found_by_name


def checked_argument_dereferences(body, name):
    if _IDENTIFIER.fullmatch(name):
        return [(index, kind) for index, kind in _all_checked_argument_accesses(body, {name})[name]
                if kind == "dereference"]
    found = []
    for match in _SAFE_CALL.finditer(body):
        open_paren = match.end() - 1
        arguments = split_top_level(body[open_paren + 1:closing(body, open_paren)], angles=False)
        for position in SAFE[match.group(1)]:
            if position < len(arguments):
                offset, argument = arguments[position]
                found.extend((open_paren + 1 + offset + index, kind)
                             for index, kind in accesses(quiet(argument), name) if kind == "dereference")
    return found


@functools.lru_cache(maxsize=None)
def parameter_patterns(name):
    word = re.escape(name)
    operand = rf"(?<![.>:])(?:\b{word}\b|\b(?:reinterpret|static|const)_cast\s*{CAST_TYPE}\s*\(\s*{word}\s*\))"
    found = tuple((kind, re.compile(pattern)) for kind, pattern in (
        ("member", rf"{operand}\s*->"), ("index", rf"{operand}\s*\["),
        ("dereference", rf"(?:^|[=(),;{{}}!&|?:+\-]|\breturn)\s*\*\s*{operand}(?!\s*(?:->|\[))")))
    return re.compile(rf"\(?\s*{word}\b"), found


def names_parameter(argument, name):
    if _IDENTIFIER.fullmatch(name):
        return name in _argument_names(argument)
    argument = argument.strip()
    pattern = parameter_patterns(name)[0]
    while True:
        if pattern.match(argument):
            return True
        stripped = CAST.sub("", argument, count=1)
        if stripped == argument:
            return False
        argument = stripped


def accesses(body, name):
    if _IDENTIFIER.fullmatch(name):
        return sorted(_all_accesses(body, {name})[name])
    found = []
    for kind, pattern in parameter_patterns(name)[1]:
        found += [(match.end() - 1, kind) for match in pattern.finditer(body)]
    for match in RAW_CALL.finditer(body):
        open_paren = match.end() - 1
        arguments = split_top_level(body[open_paren + 1:closing(body, open_paren)], angles=False)
        for position in RAW_CALLS[match.group(1)]:
            if position < len(arguments) and names_parameter(arguments[position][1], name):
                found.append((open_paren + 1 + arguments[position][0], "library call"))
    return sorted(found)


def splice_lines(text):
    if "\r" in text:
        text = text.replace("\r\n", "\n")
    if "\\\n" not in text and not text.endswith("\\"):
        return text
    lines = []
    pending = ""
    joined = 0
    for line in text.split("\n"):
        if line.endswith("\\"):
            pending += line[:-1]
            joined += 1
            continue
        lines.append(pending + line + "\n" * joined)
        pending = ""
        joined = 0
    if joined:
        lines.append(pending + "\n" * joined)
    return "\n".join(lines)


def keep_lines(match):
    if match.group("code") is not None:
        return match.group()
    if match.group("comment") is None:
        return "LITERAL" + "\n" * match.group().count("\n")
    return re.sub(r"[^\n]", " ", match.group())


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


def _blank_comment(text, start, end):
    if "\n" not in text[start:end]:
        return " " * (end - start)
    return "\n".join(" " * len(line) for line in text[start:end].split("\n"))


def source_code(text):
    text = splice_lines(text)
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
            out.append(_blank_comment(text, index, end))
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
                    out.append("LITERAL" + "\n" * text.count("\n", index, end))
                    pos = cursor = floor = end
                    continue
            str_match = _STRING_BODY.match(text, index)
            if str_match is not None:
                start = tok_start if tok_text in _STRING_PREFIXES else index
                end = str_match.end()
                out.append(text[pos:start])
                out.append("LITERAL" + "\n" * text.count("\n", index, end))
                pos = cursor = floor = end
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
                out.append("LITERAL" + "\n" * text.count("\n", index, end))
                pos = cursor = floor = end
            else:
                cursor = floor = index + 1
    if not out:
        return text
    out.append(text[pos:])
    return "".join(out)


def anonymous_spans(text):
    spans = []
    pos = 0
    while True:
        index = text.find("namespace", pos)
        if index == -1:
            return spans
        if index == 0 or _WORD_CHAR.match(text, index - 1) is None:
            match = _ANON_NAMESPACE_AT.match(text, index)
            if match is not None:
                brace = match.end() - 1
                spans.append((brace, progress.body_end(text, brace)))
                pos = match.end()
                continue
        pos = index + 9


def internal_linkage(text, start, spans):
    for open_brace, close in spans:
        if open_brace < start < close:
            return True
    boundary = text.rfind(";", 0, start)
    pos = text.rfind("{", boundary + 1, start)
    if pos > boundary:
        boundary = pos
    pos = text.rfind("}", boundary + 1, start)
    if pos > boundary:
        boundary = pos
    if "static" not in text[boundary + 1:start]:
        return False
    return _STATIC_KEYWORD.search(text, boundary + 1, start) is not None


def _iter_definitions(text):
    if progress.DEFINITION.pattern != _DEFINITION_PATTERN:
        yield from progress.DEFINITION.finditer(text)
        return
    pos = 0
    while True:
        index = text.find("APS5_VABI", pos)
        if index == -1:
            return
        if index == 0 or _WORD_CHAR.match(text, index - 1) is None:
            match = _DEFINITION_AT.match(text, index)
            if match is not None:
                yield match
                pos = match.end()
                continue
        pos = index + 9


def text_before(text, end):
    while end > 0 and text[end - 1].isspace():
        end -= 1
    return text[max(0, end - 256):end]


def split_parameters(signature):
    parts = [part for _, part in split_top_level(signature)] if signature.strip() else []
    variadic = bool(parts) and "..." in _DEFAULT_ARGUMENT.split(parts[-1], maxsplit=1)[0]
    return parts[:-1] if variadic else parts, variadic


def parameter_shape(parts):
    return tuple("*" in declared or "[" in declared for declared in (_DEFAULT_ARGUMENT.split(part, maxsplit=1)[0] for part in parts))


def required_count(parts):
    return sum(_DEFAULT_ARGUMENT.search(part) is None for part in parts)


def declaration_statements(text):
    starts = []
    ends = []
    scopes = []
    start = 0
    for edge in _SCOPE_EDGE.finditer(text):
        if all(scopes):
            starts.append(start)
            ends.append(edge.start())
        if edge.group() == "{":
            scopes.append(_SCOPE_HEAD.search(_DECLARATION_EXTRAS.sub(" ", text[start:edge.start()])) is not None)
        elif edge.group() == "}" and scopes:
            scopes.pop()
        start = edge.end()
    return starts, ends


def declares(text, start, statements):
    starts, ends = statements
    index = bisect.bisect_right(starts, start) - 1
    if index < 0 or start >= ends[index]:
        return False
    head = _ACCESS_LABEL.sub(" ", _DECLARATION_EXTRAS.sub(" ", text[starts[index]:start]))
    return "=" not in head and "(" not in head


class Defaults:
    def __init__(self, name, source, signature):
        parts, _ = split_parameters(signature)
        self.name = name
        self.source = source
        self.shape = parameter_shape(parts)
        self.required = required_count(parts)


class Helper:
    def __init__(self, name, source, internal, exported, signature, body):
        self.name = name
        self.source = source
        self.internal = internal
        self.exported = exported
        parts, self.variadic = split_parameters(signature)
        self.pointers = [next(iter(pointer_parameters(part)), None) for part in parts]
        self.required = required_count(parts)
        self.shape = parameter_shape(parts)
        self.body = body


class UnmodeledHelper:
    def __init__(self, name, source, internal, signature):
        parts, self.variadic = split_parameters(signature)
        self.name = name
        self.source = source
        self.internal = internal
        self.required = required_count(parts)
        self.max_args = len(parts)


def helper_definitions(text, source=None, header=False):
    spans = anonymous_spans(text)
    statements = None
    for match in _HELPER_NAME.finditer(text):
        name = match.group(1)
        if name in _NOT_HELPERS or name[0].isdigit():
            continue
        before = text_before(text, match.start())
        if not before or not (before[-1].isalnum() or before[-1] in "_*&>:"):
            continue
        open_paren = match.end(2)
        close_paren = closing(text, open_paren)
        signature = text[open_paren + 1:close_paren]
        body = _HELPER_BODY.match(text, close_paren + 1)
        if body is None:
            if _DEFAULT_ARGUMENT.search(signature) and _PROTOTYPE_END.match(text, close_paren + 1) is not None:
                statements = declaration_statements(text) if statements is None else statements
                if declares(text, match.start(), statements):
                    yield Defaults(name, None if header else source, signature)
            continue
        if "*" not in signature and "[" not in signature:
            continue
        internal = internal_linkage(text, match.start(), spans)
        start = body.end() - 1
        yield Helper(name, source, internal and not header, before.endswith("APS5_VABI") and not internal,
                     signature, text[start:progress.body_end(text, start) + 1])


def unmodeled_helpers(text, source=None, header=False):
    spans = anonymous_spans(text)
    found = []
    for match in _HELPER_NAME.finditer(text):
        name = match.group(1)
        if name in _NOT_HELPERS or name[0].isdigit():
            continue
        before = text_before(text, match.start())
        if not before or not (before[-1].isalnum() or before[-1] in "_*&>:"):
            continue
        open_paren = match.end(2)
        close_paren = closing(text, open_paren)
        signature = text[open_paren + 1:close_paren]
        if _HELPER_BODY.match(text, close_paren + 1) is None:
            continue
        if "*" in signature or "[" in signature:
            continue
        internal = internal_linkage(text, match.start(), spans)
        found.append(UnmodeledHelper(name, source, internal and not header, signature))
    return found


def _all_parameter_names(signature):
    names = set()
    for _, part in split_top_level(signature):
        part = part.split("=")[0].strip()
        if not part:
            continue
        pointer = re.search(r"\(\s*\*+\s*([A-Za-z_]\w*)\s*(?:\[[^\]]*\])?\s*\)", part)
        if pointer is not None:
            names.add(pointer.group(1))
            continue
        if "(" in part:
            continue
        part = re.sub(r"\[[^\]]*\]$", "", part).strip()
        match = _PARAM_NAME.search(part)
        if match is not None:
            names.add(match.group(1))
    return names


def _has_local_binding(body, parameter_names, called):
    if called in parameter_names:
        return True
    word = re.escape(called)
    if re.search(rf"(?:^|[;{{}},(\n])\s*(?:const\s+|volatile\s+|static\s+|auto\s+|constexpr\s+)*\b{word}\s*(?:=|\{{)", body):
        return True
    if re.search(rf"\b(?:auto|decltype\s*\([^)]*\)|using)\s+(?:const\s+|volatile\s+|[&*]\s*)*{word}\b", body):
        return True
    return False


def _strip_casts_only(argument):
    argument = argument.strip()
    while True:
        stripped = _CAST_ONLY.sub("", argument, count=1).lstrip()
        if stripped == argument:
            return argument
        argument = stripped


def _is_safe_offset_tail(tail, name):
    tail = tail.strip()
    if not tail:
        return True
    if tail[0] not in "+-" or tail.startswith(("++", "--", "->")):
        return False
    offset = tail[1:].strip()
    if not offset or _UNSAFE_OFFSET.search(offset) is not None or _word_pattern(name).search(offset) is not None:
        return False
    depth = 0
    for character in offset:
        if character == "(":
            depth += 1
        elif character == ")":
            depth -= 1
            if depth < 0:
                return False
    return depth == 0


def _safe_wrapper_addressed_access(argument, name, index, kind):
    if not _addressed_access(argument, name, index, kind):
        return False
    if kind == "member":
        return _SAFE_FIELD_TAIL.fullmatch(argument[index + 1:]) is not None
    if kind == "index":
        end = argument.find("]", index + 1)
        return end != -1 and _SAFE_FIELD_TAIL.fullmatch(" x" + argument[end + 1:]) is not None and not re.search(rf"\b{re.escape(name)}\b", argument[index + 1:end])
    return False


def _word_pattern(name):
    pattern = _WORD_BOUNDARY_CACHE.get(name)
    if pattern is None:
        pattern = re.compile(rf"(?<![.>])(?<!::)\b{re.escape(name)}\b")
        _WORD_BOUNDARY_CACHE[name] = pattern
    return pattern


def _passes_plain_pointer(argument, name):
    argument = _strip_casts_only(argument)
    if not argument:
        return False
    if argument.startswith("("):
        end = closing(argument, 0)
        if argument[end:end + 1] != ")":
            return False
        inner = argument[1:end]
        tail = argument[end + 1:]
        return _passes_plain_pointer(inner, name) and _is_safe_offset_tail(tail, name)
    match = re.match(rf"{re.escape(name)}\b", argument)
    if match is None:
        return False
    return _is_safe_offset_tail(argument[match.end():], name)


def _is_safe_null_check(text, start, end):
    before = text[max(0, start - 32):start]
    after = text[end:end + 32]
    if _SAFE_NULL_COMPARE_RIGHT.match(after) or _SAFE_NULL_COMPARE_LEFT.search(before):
        return True
    if _SAFE_BOOL_BEFORE.search(before) and _SAFE_BOOL_AFTER.match(after):
        return True
    return False


def _safe_wrapper_addressed_accesses(evaluated_body, names, helpers, source, parameter_names=()):
    found_by_name = {name: set() for name in names}
    if helpers is None or "&" not in evaluated_body or ("->" not in evaluated_body and "[" not in evaluated_body):
        return found_by_name
    for match in _HELPER_NAME.finditer(evaluated_body):
        called = match.group(1)
        if called in _NOT_HELPERS or called not in helpers.by_name:
            continue
        if called in helpers.macros or _has_local_binding(evaluated_body, parameter_names, called):
            continue
        before = text_before(evaluated_body, match.start())
        if before.endswith((".", "->", "::")):
            continue
        open_paren = match.end(2)
        inside = evaluated_body[open_paren + 1:closing(evaluated_body, open_paren)]
        if "&" not in inside:
            continue
        arguments = split_arguments(inside) if inside.strip() else []
        safe_positions = helpers.safe_positions_for_call(called, len(arguments), source)
        if not safe_positions:
            continue
        for position in safe_positions:
            if position < len(arguments):
                offset, argument = arguments[position]
                if "&" not in argument:
                    continue
                active = {name for name in names if name in argument}
                if not active:
                    continue
                cleaned = quiet(argument)
                per_arg = _all_accesses(cleaned, active)
                base = open_paren + 1 + offset
                for name, hits in per_arg.items():
                    for index, kind in hits:
                        if _safe_wrapper_addressed_access(cleaned, name, index, kind):
                            found_by_name[name].add((base + index, kind))
    return found_by_name


def _address_only_accesses(body, names, parameter_names=(), macros=()):
    found_by_name = {name: set() for name in names}
    if "&" not in body or not ADDRESS_ONLY:
        return found_by_name
    for match in _HELPER_NAME.finditer(body):
        called = match.group(1)
        positions = ADDRESS_ONLY.get(called)
        if positions is None or called in _NOT_HELPERS:
            continue
        if called in macros or _has_local_binding(body, parameter_names, called):
            continue
        before = text_before(body, match.start())
        if before.endswith((".", "->")) or _MEMBER_TEMPLATE.search(before) or _qualified_name(before):
            continue
        if match.group(2).strip():
            continue
        open_paren = match.end(2)
        inside = body[open_paren + 1:closing(body, open_paren)]
        if "&" not in inside:
            continue
        arguments = split_arguments(inside) if inside.strip() else []
        for position in positions:
            if position >= len(arguments):
                continue
            offset, argument = arguments[position]
            if "&" not in argument:
                continue
            active = {name for name in names if name in argument}
            if not active:
                continue
            cleaned = quiet(argument)
            base = open_paren + 1 + offset
            for name, hits in _all_accesses(cleaned, active).items():
                for index, kind in hits:
                    if _safe_wrapper_addressed_access(cleaned, name, index, kind):
                        found_by_name[name].add((base + index, kind))
    return found_by_name


class Helpers:
    def __init__(self, definitions, macros=(), unmodeled=()):
        self.by_name = {}
        self.defaults = {}
        self.steps = {}
        self.chains = {}
        self.macros = frozenset(macros)
        self.unmodeled = {}
        self._safe_param_ids = None
        for definition in definitions:
            by_name = self.defaults if isinstance(definition, Defaults) else self.by_name
            by_name.setdefault(definition.name, []).append(definition)
        for entry in unmodeled:
            self.unmodeled.setdefault(entry.name, []).append(entry)

    def _has_unmodeled_overload(self, name, count, source):
        for entry in self.unmodeled.get(name, ()):
            if entry.internal and entry.source != source:
                continue
            if entry.required <= count and (entry.variadic or count <= entry.max_args):
                return True
        return False

    def safety_candidates(self, name, count, source):
        if name in self.macros or self._has_unmodeled_overload(name, count, source):
            return []
        found = [helper for helper in self.by_name.get(name, ())
                 if self.accepts(helper, count, source) and (not helper.internal or helper.source == source)]
        return [] if any(helper.exported for helper in found) else found

    def _safe_positions_from(self, called, count, source, safe_ids):
        if called in SAFE:
            return SAFE[called]
        candidates = self.safety_candidates(called, count, source)
        if not candidates:
            return ()
        common = None
        for candidate in candidates:
            positions = safe_ids.get(id(candidate), ())
            if not positions:
                return ()
            common = set(positions) if common is None else common & set(positions)
            if not common:
                return ()
        return tuple(sorted(common))

    def _compute_safe_params(self):
        if self._safe_param_ids is not None:
            return self._safe_param_ids
        safe_ids = {}
        pending = []
        for helpers in self.by_name.values():
            for helper in helpers:
                if helper.exported or not helper.pointers:
                    continue
                if "Guest" not in helper.body and not any(
                    called in self.by_name for called, _ in _HELPER_NAME.findall(helper.body)
                ):
                    continue
                active = {position: name for position, name in enumerate(helper.pointers) if name is not None and name in helper.body}
                if not active:
                    continue
                uneval = quiet(helper.body, safe=False)
                unchecked = quiet(helper.body)
                active_names = set(active.values())
                direct = _all_accesses(unchecked, active_names)
                checked = _all_checked_argument_accesses(uneval, active_names)
                active = {
                    position: name for position, name in active.items()
                    if not direct[name] and not checked[name]
                }
                if not active:
                    continue
                helper_params = {name for name in helper.pointers if name is not None}
                calls = []
                for match in _HELPER_NAME.finditer(uneval):
                    called = match.group(1)
                    if called in UNEVALUATED or (called in _NOT_HELPERS and called not in SAFE):
                        continue
                    if called not in SAFE and (called not in self.by_name or called in self.macros or _has_local_binding(uneval, helper_params, called)):
                        continue
                    if text_before(uneval, match.start()).endswith((".", "->", "::")):
                        continue
                    open_paren = match.end(2)
                    inside = uneval[open_paren + 1:closing(uneval, open_paren)]
                    if not inside.strip():
                        continue
                    arguments = split_arguments(inside)
                    calls.append((called, open_paren + 1, arguments))
                if not calls:
                    continue
                for position, name in active.items():
                    word = _word_pattern(name)
                    matches = list(word.finditer(uneval))
                    if not matches:
                        continue
                    call_args = []
                    for called, base, arguments in calls:
                        for arg_pos, (offset, argument) in enumerate(arguments):
                            if name in argument and word.search(argument) and _passes_plain_pointer(argument, name):
                                call_args.append((called, len(arguments), arg_pos, base + offset, base + offset + len(argument)))
                    if not call_args:
                        continue
                    if all(
                        any(start <= m.start() and m.end() <= end for _, _, _, start, end in call_args)
                        or _is_safe_null_check(uneval, m.start(), m.end())
                        for m in matches
                    ):
                        pending.append((helper, position, uneval, matches, call_args))
        changed = True
        while changed:
            changed = False
            remaining = []
            for item in pending:
                helper, position, uneval, matches, call_args = item
                allowed = []
                for called, count, arg_pos, start, end in call_args:
                    if arg_pos in self._safe_positions_from(called, count, helper.source, safe_ids):
                        allowed.append((start, end))
                if allowed and all(
                    any(start <= m.start() and m.end() <= end for start, end in allowed)
                    or _is_safe_null_check(uneval, m.start(), m.end())
                    for m in matches
                ):
                    safe_ids.setdefault(id(helper), set()).add(position)
                    changed = True
                else:
                    remaining.append(item)
            pending = remaining
        self._safe_param_ids = safe_ids
        return safe_ids

    def safe_positions_for_call(self, called, count, source):
        safe_ids = self._compute_safe_params()
        return self._safe_positions_from(called, count, source, safe_ids)

    def accepts(self, helper, count, source):
        if count > len(helper.pointers):
            return helper.variadic
        return helper.required <= count or any(
            declared.required <= count and declared.shape == helper.shape and declared.source in (None, source)
            for declared in self.defaults.get(helper.name, ()))

    def candidates(self, name, count, source, caller=None):
        found = [helper for helper in self.by_name.get(name, ())
                 if helper is not caller and self.accepts(helper, count, source) and (not helper.internal or helper.source == source)]
        found = [helper for helper in found if helper.source == source] or found
        return [] if any(helper.exported for helper in found) else found

    def passed(self, original, names, source, caller=None):
        body = quiet(original, safe=False)
        unchecked = quiet(original)
        for match in _HELPER_NAME.finditer(body):
            called = match.group(1)
            if called in _NOT_HELPERS or called not in self.by_name:
                continue
            before = text_before(body, match.start())
            if before.endswith((".", "->", "std::")):
                continue
            if unchecked[match.start()] != body[match.start()] and _ADDRESS_OF.search(before):
                continue
            open_paren = match.end(2)
            inside = body[open_paren + 1:closing(body, open_paren)]
            arguments = split_arguments(inside) if inside.strip() else []
            qualified = before.endswith("::")
            for helper in self.candidates(called, len(arguments), source, caller if qualified else None) or self.candidates(called, len(arguments), source):
                for position, (offset, argument) in enumerate(arguments[:len(helper.pointers)]):
                    if helper.pointers[position] is not None:
                        for name in names:
                            if name in argument and passes_pointer(argument, name):
                                yield name, open_paren + 1 + offset, helper, position

    def calls(self, body, names, source):
        found = {name: [] for name in names}
        for name, index, helper, position in self.passed(body, names, source):
            if chain := self.access_chain(helper, position):
                found[name].append((index, chain))
        return found

    def step(self, helper, position):
        key = (id(helper), position)
        if key not in self.steps:
            name = helper.pointers[position]
            body = quiet(helper.body)
            direct = _all_accesses(body, {name})[name] or _all_checked_argument_accesses(quiet(helper.body, safe=False), {name})[name]
            onward = [] if direct else [(target, place) for _, _, target, place in self.passed(helper.body, {name}, helper.source, helper)]
            self.steps[key] = bool(direct), onward
        return self.steps[key]

    def access_chain(self, helper, position):
        start = (id(helper), position)
        if start not in self.chains:
            self.chains[start] = None
            queue, seen = [(helper, position, (helper.name,))], {start}
            for current, place, chain in queue:
                direct, onward = self.step(current, place)
                if direct:
                    self.chains[start] = chain
                    break
                for target, target_place in onward:
                    key = (id(target), target_place)
                    if key not in seen:
                        seen.add(key)
                        queue.append((target, target_place, (*chain, target.name)))
        return self.chains[start]


def split_arguments(text):
    masked = _TEMPLATE_ARGUMENTS.sub(lambda match: match.group() if _LOGICAL_AND.search(match.group()) else match.group().replace(",", " "), text)
    return [(offset, text[offset:offset + len(part)]) for offset, part in split_top_level(masked, angles=False)]


def conditional_branches(expression):
    depth = nested = 0
    question = level = None
    for index, character in enumerate(expression):
        if character in "([{":
            depth += 1
        elif character in ")]}":
            depth -= 1
        elif character == "?" and question is None and depth <= 0:
            question, level = index, depth
        elif character == "?" and depth == level:
            nested += 1
        elif character == ":" and depth == level and "::" not in (expression[index - 1:index + 1], expression[index:index + 2]):
            if nested == 0:
                return expression[question + 1:index], expression[index + 1:]
            nested -= 1
    return ()


def passes_pointer(argument, name):
    argument = _strip_leading_casts(argument)
    if branches := conditional_branches(argument):
        return any(passes_pointer(branch, name) for branch in branches)
    match = re.match(rf"\(*\s*{re.escape(name)}\b[\s)]*", argument)
    return match is not None and (match.end() == len(argument) or argument[match.end()] == "+" or argument[match.end()] == "-" and argument[match.end() + 1:match.end() + 2] != ">")


def audit_text(text, helpers=None, source=None, follow_helpers=True):
    results = []
    spans = anonymous_spans(text)
    line_pos = 0
    line_base = 1
    for match in _iter_definitions(text):
        if internal_linkage(text, match.start(), spans):
            continue
        open_paren = text.index("(", match.start(1))
        close_paren = closing(text, open_paren)
        parameters = pointer_parameters(text[open_paren + 1:close_paren])
        if not parameters:
            continue
        body_start = match.end() - 1
        original_body = text[body_start:progress.body_end(text, body_start) + 1]
        active = [parameter for parameter in parameters if parameter in original_body]
        if not active:
            continue
        active_set = set(active)
        body = quiet(original_body)
        by_param = _all_accesses(body, active_set)
        evaluated_body = None
        if "Guest" in original_body and _SAFE_CALL.search(original_body) is not None:
            evaluated_body = quiet(original_body, safe=False)
            checked = _all_checked_argument_accesses(evaluated_body, active_set)
        else:
            checked = None
        if "&" in original_body and ("->" in original_body or "[" in original_body):
            if evaluated_body is None:
                evaluated_body = quiet(original_body, safe=False)
            parameter_names = _all_parameter_names(text[open_paren + 1:close_paren])
            suppressed = _safe_wrapper_addressed_accesses(evaluated_body, active_set, helpers, source, parameter_names)
            address_only = _address_only_accesses(
                evaluated_body, active_set, parameter_names, helpers.macros if helpers is not None else ())
            for parameter in active:
                dropped = suppressed[parameter] | address_only[parameter]
                if dropped:
                    by_param[parameter] = [hit for hit in by_param[parameter] if hit not in dropped]
                    if checked is not None and checked[parameter]:
                        checked[parameter] = [hit for hit in checked[parameter] if hit not in dropped]
        line_base += text.count("\n", line_pos, body_start)
        line_pos = body_start
        through = helpers.calls(original_body, active_set, source) if (helpers is not None and follow_helpers) else {}
        for parameter in active:
            hits = by_param[parameter]
            passed = sorted(through.get(parameter, ()))
            if passed:
                hits = hits + [(index, HELPER_KIND) for index, _ in passed]
            if checked is not None and checked[parameter]:
                hits = sorted(hits + checked[parameter])
            elif len(hits) > 1:
                hits = sorted(hits)
            if hits:
                line = line_base + original_body.count("\n", 0, hits[0][0])
                entry = {"function": match.group(1), "parameter": parameter, "line": line, "kinds": sorted({kind for _, kind in hits})}
                if passed:
                    entry["helpers"] = sorted({" > ".join(chain) for _, chain in passed})
                results.append(entry)
    return results


def _library_sources(library, suffixes=(".cpp",)):
    sources = []
    for root, dirs, files in os.walk(library):
        dirs[:] = [name for name in dirs if name != "tests"]
        root_path = Path(root)
        for name in files:
            if name.endswith(suffixes):
                sources.append(root_path / name)
    sources.sort()
    return sources


def library_helpers(library):
    definitions = []
    macros = set()
    unmodeled = []
    for source in _library_sources(library, (".cpp", ".hpp", ".h", ".inl")):
        text = source_code(source.read_text(encoding="utf-8", errors="ignore"))
        header = source.suffix != ".cpp"
        definitions.extend(helper_definitions(text, source, header=header))
        macros.update(_MACRO_NAME.findall(text))
        unmodeled.extend(unmodeled_helpers(text, source, header=header))
    return Helpers(definitions, macros=macros, unmodeled=unmodeled)


class _LazyHelpers:
    def __init__(self, library):
        self._library = library
        self._helpers = None

    def _load(self):
        if self._helpers is None:
            self._helpers = library_helpers(self._library)
        return self._helpers

    @property
    def by_name(self):
        return self._load().by_name

    @property
    def macros(self):
        return self._load().macros

    def safe_positions_for_call(self, called, count, source):
        return self._load().safe_positions_for_call(called, count, source)

    def calls(self, body, names, source):
        return self._load().calls(body, names, source)


def audit(libraries, follow_helpers=False):
    report = []
    for library in libraries:
        helpers = library_helpers(library) if follow_helpers else _LazyHelpers(library)
        for source in _library_sources(library):
            raw = source.read_text(encoding="utf-8", errors="ignore")
            if "APS5_VABI" not in raw and "\\\n" not in raw and "\\\r\n" not in raw:
                continue
            text = source_code(raw)
            for entry in audit_text(text, helpers, source, follow_helpers=follow_helpers):
                report.append({"library": library.name, "file": source.relative_to(ROOT).as_posix(), **entry})
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(description="List exported functions that access a guest pointer parameter directly instead of through GuestCopyIn, GuestCopyOut or the CopyGuest* helpers. A report by default; --require-zero makes it a gate for the named libraries, and it follows a pointer passed to another function only with --follow-helpers. Definitions with internal linkage are callbacks rather than exports and are left out.")
    parser.add_argument("libraries", nargs="*", help="library directories under core/libs/prx (default: all)")
    parser.add_argument("--json", action="store_true", help="print the findings as JSON")
    parser.add_argument("--require-zero", action="store_true", help="exit 1 when any finding is reported")
    parser.add_argument("--follow-helpers", action="store_true", help="also report a parameter that is passed to a non-exported function of the same library which accesses it directly, and name that function")
    args = parser.parse_args(argv)
    available = {path.name for path in PRX.iterdir() if path.is_dir() and not path.is_symlink()}
    names = list(dict.fromkeys(args.libraries)) or sorted(available)
    missing = [name for name in names if name not in available]
    if missing:
        parser.error(f"not a library under core/libs/prx: {', '.join(missing)}")
    report = audit([PRX / name for name in names], args.follow_helpers)
    try:
        if args.json:
            print(json.dumps(report, indent=2))
            sys.stdout.flush()
            return 1 if args.require_zero and report else 0
        for entry in report:
            through = f" through {', '.join(entry['helpers'])}" if "helpers" in entry else ""
            print(f"{entry['file']}:{entry['line']}: {entry['function']}: parameter {entry['parameter']} ({', '.join(entry['kinds'])}){through}")
        counts = Counter(entry["library"] for entry in report)
        print(f"{len(report)} direct guest pointer accesses in {len({(e['file'], e['function']) for e in report})} exported functions")
        if args.follow_helpers:
            print(f"{sum(entry['kinds'] == [HELPER_KIND] for entry in report)} of them only through a helper function")
        for library, count in counts.most_common():
            print(f"  {count:5} {library}")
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
    return 1 if args.require_zero and report else 0


if __name__ == "__main__":
    raise SystemExit(main())
