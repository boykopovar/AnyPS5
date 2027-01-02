import argparse
import hashlib
import itertools
import json
import os
import posixpath
import re
import struct
import subprocess
import sys
import tempfile
from collections import defaultdict, deque
from pathlib import Path, PureWindowsPath

import nid_names
import progress

ROOT = Path(__file__).resolve().parent.parent
PRX = ROOT / "core" / "libs" / "prx"
MODULE_SUFFIX = "#"
TLS_GET_ADDR_NID = nid_names.compute_nid("__tls_get_addr")
CLASSES = ("implemented", "partial", "stub", "absent", "module")
CONDITIONAL = re.compile(r"(?:if|else|for|while|do|switch|case|default|try|catch|co_await|co_yield)\b")
BRANCHING = re.compile(r"\?|&&|\|\||\b(?:and|or)\b")
EXIT = re.compile(r"\b(?:return|co_return|goto)\b")
FLOW_TOKEN = re.compile(r"\w+|[()[\]{}]")
PREPROCESSOR_LINE = re.compile(r"^[ \t]*#[ \t]*(ifdef|ifndef|if|elifdef|elifndef|elif|else|endif)\b[^\n]*$", re.M)
_STATEMENT_DELIM = re.compile(r"[()[\]{};]")
_LAMBDA_BEFORE = re.compile(r"\b(?:co_await|co_yield|throw)$")
_QUALIFIED_KEYWORDS = frozenset({
    "return", "else", "do", "throw", "co_return", "co_await", "co_yield",
    "and", "or", "not", "xor", "bitand", "bitor", "compl",
})
_WRAPPER_CANDIDATE = re.compile(r"\)\s*(?:const\s*)?(?:noexcept\s*)?(?:->\s*[\w:<>*&\s]+?)?\{")
BRANCH_VARIANT_LIMIT = 256
PE_DIRECTORY_OFFSET = {0x20b: 112, 0x10b: 96}
ELF_SYMBOL_TAGS = {
    2: "DT_PLTRELSZ", 7: "DT_RELA", 8: "DT_RELASZ", 9: "DT_RELAENT",
    17: "DT_REL", 18: "DT_RELSZ", 20: "DT_PLTREL", 23: "DT_JMPREL",
    4: "DT_HASH", 5: "DT_STRTAB", 6: "DT_SYMTAB",
    10: "DT_STRSZ", 11: "DT_SYMENT", 0x6ffffef5: "DT_GNU_HASH",
    0x61000035: "DT_SCE_STRTAB", 0x61000037: "DT_SCE_STRSZ", 0x61000039: "DT_SCE_SYMTAB",
    0x6100003b: "DT_SCE_SYMENT",
}
SCE_DYNLIBDATA = 0x61000000
SCE_SYMTABSZ = 0x6100003f
SCE_TABLE_TAGS = (0x61000035, 0x61000037, 0x61000039, 0x6100003b)
SCE_MODULE_NAME_TAGS = (0x6100000d, 0x61000043)


class AuditError(Exception):
    pass


def take(data, offset, size, path, what):
    if offset < 0 or size < 0 or offset + size > len(data):
        raise AuditError(f"{path}: {what} at 0x{offset:x} with size {size} lies outside the file ({len(data)} bytes)")
    return data[offset:offset + size]


def unpack(layout, data, offset, path, what):
    return struct.unpack(layout, take(data, offset, struct.calcsize(layout), path, what))


def cstring(data, offset, limit, path, what, encoding="utf-8", errors="surrogateescape"):
    end = data.find(b"\0", offset, limit)
    if offset < 0 or offset >= limit or end < 0:
        raise AuditError(f"{path}: {what} at 0x{offset:x} is not a NUL-terminated string inside 0x{limit:x} bytes")
    try:
        return data[offset:end].decode(encoding, errors=errors)
    except UnicodeDecodeError as error:
        raise AuditError(f"{path}: {what} at 0x{offset:x} is not {encoding}: {error}") from error


def elf_sections(path, data):
    header = unpack("<16sHHIQQQIHHHHHH", data, 0, path, "ELF header")
    ident, section_offset, section_size, section_count = header[0], header[6], header[11], header[12]
    if ident[4] != 2 or ident[5] != 1 or section_size != 64:
        raise AuditError(f"{path}: only little-endian ELF64 with 64-byte section headers is supported (class {ident[4]}, data {ident[5]}, shentsize {section_size})")
    if ident[6] != 1 or header[3] != 1:
        raise AuditError(f"{path}: unsupported ELF version (identification {ident[6]}, object {header[3]})")
    if not section_offset:
        raise AuditError(f"{path}: ELF file without a section header table is not supported")
    if not section_count:
        section_count = unpack("<IIQQQQIIQQ", data, section_offset, path, "extended section count")[5]
    take(data, section_offset, section_count * 64, path, "section header table")
    return [unpack("<IIQQQQIIQQ", data, section_offset + index * 64, path, f"section header {index}") for index in range(section_count)]


def elf_program_segments(path, data):
    header = unpack("<16sHHIQQQIHHHHHH", data, 0, path, "ELF header")
    ident, program_offset, program_size, program_count = header[0], header[5], header[9], header[10]
    if ident[6] != 1 or header[3] != 1:
        raise AuditError(f"{path}: unsupported ELF version (identification {ident[6]}, object {header[3]})")
    if ident[4] != 2 or ident[5] != 1 or program_size != 56 or not program_offset or not program_count:
        raise AuditError(f"{path}: sectionless ELF needs little-endian ELF64 program headers")
    take(data, program_offset, program_count * program_size, path, "program header table")
    segments = [unpack("<IIQQQQQQ", data, program_offset + index * program_size, path, f"program header {index}") for index in range(program_count)]
    loads = []
    for segment in segments:
        if segment[0] == 1:
            _, _, offset, _, _, file_size, mem_size, _ = segment
            if file_size > mem_size:
                raise AuditError(f"{path}: load segment file size {file_size} exceeds memory size {mem_size}")
            if file_size:
                take(data, offset, file_size, path, "load segment")
            loads.append(segment)
    return segments, loads


def elf_file_offset(path, data, loads, address, size, what):
    for segment in loads:
        _, _, offset, virtual, _, file_size, _, _ = segment
        if address >= virtual and address - virtual <= file_size:
            result = offset + address - virtual
            covered = virtual + file_size
            for following in sorted(loads, key=lambda item: item[3]):
                next_offset, next_virtual, next_size = following[2], following[3], following[5]
                if next_virtual <= covered and next_offset - next_virtual == offset - virtual:
                    covered = max(covered, next_virtual + next_size)
            if address + size <= covered:
                take(data, result, size, path, what)
                return result
    raise AuditError(f"{path}: {what} address 0x{address:x} is outside file-backed load segments")


def elf_program_dynamic_symbols(path, data, sections=None):
    segments, loads = elf_program_segments(path, data)

    def file_offset(address, size, what):
        return elf_file_offset(path, data, loads, address, size, what)

    dynamic_segments = [segment for segment in segments if segment[0] == 2]
    if len(dynamic_segments) != 1:
        raise AuditError(f"{path}: expected one dynamic segment, found {len(dynamic_segments)}")
    _, _, dynamic_offset, _, _, dynamic_size, _, _ = dynamic_segments[0]
    take(data, dynamic_offset, dynamic_size, path, "dynamic segment")
    dynamic = {}
    needed_offsets = []
    symbol_table_sizes = set()
    terminated = False
    for position in range(0, dynamic_size - 15, 16):
        tag, value = unpack("<qQ", data, dynamic_offset + position, path, "dynamic entry")
        if tag == 0:
            terminated = True
            break
        if tag == SCE_SYMTABSZ:
            symbol_table_sizes.add(value)
        if tag == 1:
            needed_offsets.append(value)
        elif tag in ELF_SYMBOL_TAGS and dynamic.get(tag, value) != value:
            raise AuditError(f"{path}: conflicting duplicate {ELF_SYMBOL_TAGS[tag]} at 0x{dynamic_offset + position:x}")
        else:
            dynamic[tag] = value
    if not terminated:
        raise AuditError(f"{path}: dynamic segment is not terminated by DT_NULL")
    if any(tag in dynamic for tag in SCE_TABLE_TAGS):
        if len(symbol_table_sizes) > 1:
            raise AuditError(f"{path}: conflicting duplicate DT_SCE_SYMTABSZ")
        return sce_dynamic_symbols(path, data, segments, dynamic, needed_offsets)
    string_address = dynamic.get(5)
    string_size = dynamic.get(10)
    symbol_address = dynamic.get(6)
    symbol_size = dynamic.get(11)
    section_symbol_count = max((section[5] // 24 for section in sections or () if section[1] == 11), default=None)
    if sections is not None and not section_symbol_count and symbol_address is None:
        if not needed_offsets:
            return {}, set(), set()
        if string_address is None or not string_size:
            raise AuditError(f"{path}: incomplete dynamic string table")
        string_offset = file_offset(string_address, string_size, "dynamic string table")
        return dynamic_symbol_entries(path, data, string_offset, string_size, 0, 0, needed_offsets)
    if None in (string_address, string_size, symbol_address, symbol_size) or symbol_size != 24 or string_size == 0:
        raise AuditError(f"{path}: incomplete dynamic string or symbol table")
    string_offset = file_offset(string_address, string_size, "dynamic string table")

    symbol_count = None
    if 4 in dynamic:
        hash_offset = file_offset(dynamic[4], 8, "SysV hash table")
        buckets, chains = unpack("<II", data, hash_offset, path, "SysV hash header")
        file_offset(dynamic[4], 8 + 4 * (buckets + chains), "SysV hash table")
        symbol_count = chains
    elif 0x6ffffef5 in dynamic:
        hash_offset = file_offset(dynamic[0x6ffffef5], 16, "GNU hash header")
        buckets, first_symbol, bloom_count, _ = unpack("<IIII", data, hash_offset, path, "GNU hash header")
        file_offset(dynamic[0x6ffffef5], 16 + bloom_count * 8 + buckets * 4, "GNU hash prefix")
        bucket_offset = hash_offset + 16 + bloom_count * 8
        bucket_data = take(data, bucket_offset, buckets * 4, path, "GNU hash buckets")
        chain_offset = bucket_offset + buckets * 4
        maximum = first_symbol - 1
        visited_chain_entries = set()
        for index in struct.unpack(f"<{buckets}I", bucket_data) if buckets else ():
            if index == 0:
                continue
            if index < first_symbol:
                raise AuditError(f"{path}: GNU hash bucket index {index} precedes symbol offset {first_symbol}")
            symbol_index = index
            while symbol_index not in visited_chain_entries:
                chain_address = dynamic[0x6ffffef5] + (chain_offset - hash_offset) + (symbol_index - first_symbol) * 4
                chain_file_offset = file_offset(chain_address, 4, "GNU hash chain")
                chain_value = unpack("<I", data, chain_file_offset, path, "GNU hash chain entry")[0]
                visited_chain_entries.add(symbol_index)
                maximum = max(maximum, symbol_index)
                if chain_value & 1:
                    break
                symbol_index += 1
        symbol_count = maximum + 1
        if not visited_chain_entries:
            if section_symbol_count is not None:
                symbol_count = max(symbol_count, section_symbol_count)
            else:
                if 17 in dynamic or dynamic.get(18, 0):
                    raise AuditError(f"{path}: DT_REL cannot bound an empty GNU hash symbol table")
                for address_tag, size_tag, name in ((7, 8, "DT_RELA"), (23, 2, "DT_JMPREL")):
                    if address_tag not in dynamic and not dynamic.get(size_tag, 0):
                        continue
                    relocation_address, relocation_size = dynamic.get(address_tag), dynamic.get(size_tag)
                    if relocation_address is None or relocation_size is None or relocation_size % 24:
                        raise AuditError(f"{path}: incomplete or invalid {name} relocation table")
                    if dynamic.get(9, 24) != 24 or (address_tag == 23 and dynamic.get(20) != 7):
                        raise AuditError(f"{path}: {name} needs ELF64 RELA entries")
                    if not relocation_size:
                        continue
                    relocation_offset = file_offset(relocation_address, relocation_size, f"{name} relocation table")
                    for position in range(relocation_offset, relocation_offset + relocation_size, 24):
                        _, info, _ = unpack("<QQq", data, position, path, f"{name} relocation")
                        if info & 0xffffffff:
                            symbol_count = max(symbol_count, (info >> 32) + 1)
    if symbol_count is None:
        if section_symbol_count is None:
            raise AuditError(f"{path}: dynamic symbol table has no supported hash table")
        symbol_count = section_symbol_count
    symbol_offset = file_offset(symbol_address, symbol_count * symbol_size, "dynamic symbol table")
    return dynamic_symbol_entries(path, data, string_offset, string_size, symbol_offset, symbol_count, needed_offsets)


def dynamic_symbol_entries(path, data, string_offset, string_size, symbol_offset, symbol_count, needed_offsets):
    imports = {}
    exports = set()
    for index in range(symbol_count):
        name, info, other, section_index, _, _ = unpack("<IBBHQQ", data, symbol_offset + index * 24, path, "dynamic symbol")
        if name == 0:
            continue
        symbol = cstring(data, string_offset + name, string_offset + string_size, path, "dynamic symbol name").split(MODULE_SUFFIX, 1)[0]
        if section_index == 0:
            imports[symbol] = imports.get(symbol, True) and info >> 4 == 2
        elif info >> 4 in (1, 2, 10) and other & 3 in (0, 3):
            exports.add(symbol)
    needed = dict.fromkeys(cstring(data, string_offset + value, string_offset + string_size, path, "needed library name")
                           for value in needed_offsets)
    return imports, exports, needed.keys()


def sce_dynamic_symbols(path, data, segments, dynamic, needed_offsets):
    if any(tag in dynamic for tag in (5, 6, 10, 11)):
        raise AuditError(f"{path}: dynamic segment names both standard and SCE string or symbol tables")
    blocks = [segment for segment in segments if segment[0] == SCE_DYNLIBDATA]
    if len(blocks) != 1:
        raise AuditError(f"{path}: SCE string and symbol tables need one SCE dynamic library data segment, found {len(blocks)}")
    _, _, block_offset, _, _, block_size, _, _ = blocks[0]
    take(data, block_offset, block_size, path, "SCE dynamic library data segment")
    string_value, string_size = dynamic.get(0x61000035), dynamic.get(0x61000037)
    symbol_value, symbol_entry, symbol_bytes = dynamic.get(0x61000039), dynamic.get(0x6100003b), dynamic.get(SCE_SYMTABSZ)
    if None in (string_value, string_size, symbol_value, symbol_entry, symbol_bytes) or symbol_entry != 24 or symbol_bytes % 24 or string_size == 0:
        raise AuditError(f"{path}: incomplete SCE dynamic string or symbol table")

    def inside(value, size, what):
        if value > block_size or size > block_size - value:
            raise AuditError(f"{path}: {what} at 0x{value:x} with size {size} lies outside the SCE dynamic library data segment")
        return block_offset + value

    string_offset = inside(string_value, string_size, "SCE dynamic string table")
    symbol_offset = inside(symbol_value, symbol_bytes, "SCE dynamic symbol table")
    return dynamic_symbol_entries(path, data, string_offset, string_size, symbol_offset, symbol_bytes // 24, needed_offsets)


def elf_has_dynamic_segment(path, data, header):
    program_offset, program_size, program_count = header[5], header[9], header[10]
    if not program_count:
        return False
    if not program_offset or program_size != 56:
        raise AuditError(f"{path}: ELF needs 56-byte program headers")
    take(data, program_offset, program_count * program_size, path, "program header table")
    return any(unpack("<I", data, program_offset + index * program_size, path, "program header type")[0] == 2
               for index in range(program_count))


def elf_exports(path, data):
    header = unpack("<16sHHIQQQIHHHHHH", data, 0, path, "ELF header")
    if not header[6] or header[6] >= len(data):
        return elf_program_dynamic_symbols(path, data)[1]
    sections = elf_sections(path, data)
    names = set()
    for section_index, section in enumerate(sections):
        kind, offset, size, link, entry = section[1], section[4], section[5], section[6], section[9]
        if kind != 11:
            continue
        if entry != 24 or size % 24 or link >= len(sections) or sections[link][1] != 3:
            raise AuditError(f"{path}: invalid dynamic symbol table (entry size {entry}, size {size}, string table section {link})")
        take(data, offset, size, path, "dynamic symbol table")
        strings_offset, strings_size = sections[link][4], sections[link][5]
        take(data, strings_offset, strings_size, path, "dynamic string table")
        indexes = [candidate for candidate in sections if candidate[1] == 18 and candidate[6] == section_index]
        if len(indexes) > 1:
            raise AuditError(f"{path}: multiple extended section index tables for section {section_index}")
        for position in range(0, size, 24):
            name, info, other, index, _, _ = unpack("<IBBHQQ", data, offset + position, path, "dynamic symbol")
            if index == 0xffff:
                if not indexes or indexes[0][9] != 4 or indexes[0][5] != size // 24 * 4:
                    raise AuditError(f"{path}: invalid or missing extended section index table for section {section_index}")
                index = unpack("<I", data, indexes[0][4] + position // 24 * 4, path, "extended symbol section index")[0]
                if index >= len(sections):
                    raise AuditError(f"{path}: extended symbol section index {index} lies outside the section table")
            elif 0 < index < 0xff00 and index >= len(sections):
                raise AuditError(f"{path}: symbol section index {index} lies outside the section table")
            binding, visibility = info >> 4, other & 3
            if name == 0 or index == 0 or binding not in (1, 2, 10) or visibility not in (0, 3):
                continue
            names.add(cstring(data, strings_offset + name, strings_offset + strings_size, path, "export name").split(MODULE_SUFFIX, 1)[0])
    if elf_has_dynamic_segment(path, data, header):
        runtime_exports = elf_program_dynamic_symbols(path, data, sections)[1]
        if any(section[1] == 11 for section in sections) and names != runtime_exports:
            raise AuditError(f"{path}: ELF section exports disagree with PT_DYNAMIC")
        return runtime_exports
    return names


def elf_imports(path, data):
    header = unpack("<16sHHIQQQIHHHHHH", data, 0, path, "ELF header")
    if not header[6] or header[6] >= len(data):
        imports, _, needed = elf_program_dynamic_symbols(path, data)
        return imports, needed
    sections = elf_sections(path, data)
    symbols = {}
    needed = {}
    for section in sections:
        kind, offset, size, link, entry = section[1], section[4], section[5], section[6], section[9]
        if kind == 11:
            if entry != 24 or size % 24 or link >= len(sections) or sections[link][1] != 3:
                raise AuditError(f"{path}: invalid dynamic symbol table (entry size {entry}, size {size}, string table section {link})")
            take(data, offset, size, path, "dynamic symbol table")
            strings_offset, strings_size = sections[link][4], sections[link][5]
            take(data, strings_offset, strings_size, path, "dynamic string table")
            for position in range(0, size, 24):
                name, info, _, index, _, _ = unpack("<IBBHQQ", data, offset + position, path, "dynamic symbol")
                if name and index == 0:
                    symbol = cstring(data, strings_offset + name, strings_offset + strings_size, path, "import name")
                    symbol = symbol.split(MODULE_SUFFIX, 1)[0]
                    symbols[symbol] = symbols.get(symbol, True) and info >> 4 == 2
        elif kind == 6:
            if entry != 16 or size % 16 or link >= len(sections) or sections[link][1] != 3:
                raise AuditError(f"{path}: invalid dynamic section (entry size {entry}, size {size}, string table section {link})")
            take(data, offset, size, path, "dynamic section")
            strings_offset, strings_size = sections[link][4], sections[link][5]
            take(data, strings_offset, strings_size, path, "dynamic string table")
            terminated = False
            for position in range(0, size, 16):
                tag, value = unpack("<qQ", data, offset + position, path, "dynamic entry")
                if tag == 0:
                    terminated = True
                    break
                if tag == 1:
                    needed[cstring(data, strings_offset + value, strings_offset + strings_size, path, "needed library name")] = None
            if not terminated:
                raise AuditError(f"{path}: dynamic section is not terminated by DT_NULL")
    if elf_has_dynamic_segment(path, data, header):
        runtime_imports, _, runtime_needed = elf_program_dynamic_symbols(path, data, sections)
        section_types = {section[1] for section in sections}
        if (11 in section_types and symbols != runtime_imports) or (6 in section_types and needed.keys() != runtime_needed):
            raise AuditError(f"{path}: ELF section imports or dependencies disagree with PT_DYNAMIC")
        return runtime_imports, runtime_needed
    return symbols, needed.keys()


def elf_dynamic_strings(path, data):
    header = unpack("<16sHHIQQQIHHHHHH", data, 0, path, "ELF header")
    if not elf_has_dynamic_segment(path, data, header):
        return None
    segments, loads = elf_program_segments(path, data)
    _, _, dynamic_offset, _, _, dynamic_size, _, _ = next(segment for segment in segments if segment[0] == 2)
    tags = {}
    declared = []
    for position in range(0, dynamic_size - 15, 16):
        tag, value = unpack("<qQ", data, dynamic_offset + position, path, "dynamic entry")
        if tag == 0:
            break
        if tag in SCE_MODULE_NAME_TAGS:
            declared.append(value & 0xffffffff)
        else:
            tags.setdefault(tag, value)
    try:
        if 0x61000035 in tags:
            blocks = [segment for segment in segments if segment[0] == SCE_DYNLIBDATA]
            value, size = tags[0x61000035], tags.get(0x61000037, 0)
            if len(blocks) != 1 or value > blocks[0][5] or size > blocks[0][5] - value:
                return None
            start = blocks[0][2] + value
        elif tags.get(5) is not None and tags.get(10):
            size = tags[10]
            start = elf_file_offset(path, data, loads, tags[5], size, "dynamic string table")
        else:
            return None
    except AuditError:
        return None
    return tags, declared, start, start + size


def elf_module_identity(path, data):
    """The DT_SONAME of a module and the module names it declares (SCE tags 0x6100000d and 0x61000043): the names, besides
    its file name, by which the relinker matches a needed library to it. Names that cannot be read are no identity."""
    strings = elf_dynamic_strings(path, data)
    if not strings:
        return None, ()
    tags, declared, start, end = strings
    try:
        soname = cstring(data, start + tags[14], end, path, "SONAME") if 14 in tags else None
        names = [cstring(data, start + offset, end, path, "module name") for offset in declared]
    except AuditError:
        return None, ()
    return soname or None, tuple(name for name in names if name)


def elf_origin_paths(path, data):
    strings = elf_dynamic_strings(path, data)
    if not strings:
        return False, None
    tags, _, start, end = strings
    offset = tags.get(29, tags.get(15))
    if offset is None:
        return False, None
    search = cstring(data, start + offset, end, path, "ELF search path")
    local = any(part.rstrip("/") in ("$ORIGIN", "${ORIGIN}") for part in search.split(":"))
    return (False, local) if 29 in tags else (local, None)


def pe_headers(path, data):
    header = unpack("<I", data, 0x3c, path, "PE header offset")[0]
    if unpack("<I", data, header, path, "PE signature")[0] != 0x4550:
        raise AuditError(f"{path}: invalid PE signature at 0x{header:x}")
    section_count, optional_size = unpack("<H", data, header + 6, path, "section count")[0], unpack("<H", data, header + 20, path, "optional header size")[0]
    optional = header + 24
    magic = unpack("<H", data, optional, path, "optional header magic")[0]
    if magic not in PE_DIRECTORY_OFFSET:
        raise AuditError(f"{path}: unsupported PE optional header magic 0x{magic:x}")
    directory = PE_DIRECTORY_OFFSET[magic]
    if optional_size < directory:
        raise AuditError(f"{path}: PE optional header of {optional_size} bytes is smaller than its fixed fields")
    take(data, optional, optional_size, path, "PE optional header")
    count = unpack("<I", data, optional + directory - 4, path, "data directory count")[0]
    if count > (optional_size - directory) // 8:
        raise AuditError(f"{path}: PE data directory count {count} exceeds optional header size {optional_size}")
    headers_size = unpack("<I", data, optional + 60, path, "header size")[0]
    sections = [unpack("<8sIIIIIIHHI", data, optional + optional_size + index * 40, path, f"PE section {index}") for index in range(section_count)]

    mappings = [(section[2], max(section[1], section[3]), section[3], section[4]) for section in sections if max(section[1], section[3]) > 0]
    if headers_size:
        mappings.append((0, headers_size, headers_size, 0))

    def to_offset(address, length):
        matches = [mapping for mapping in mappings if mapping[0] <= address < mapping[0] + mapping[1]]
        if len(matches) > 1:
            raise AuditError(f"{path}: overlapping PE mappings at RVA 0x{address:x}")
        if not matches:
            raise AuditError(f"{path}: RVA 0x{address:x} is not inside any section")
        virtual, _, raw_size, raw_offset = matches[0]
        relative = address - virtual
        if relative >= raw_size or length > raw_size - relative:
            raise AuditError(f"{path}: RVA 0x{address:x} is not inside any section")
        following = [mapping[0] for mapping in mappings if address < mapping[0] < virtual + raw_size]
        boundary = min(following, default=virtual + raw_size)
        if length > boundary - address:
            raise AuditError(f"{path}: read at RVA 0x{address:x} crosses overlapping PE mappings")
        offset = raw_offset + relative
        take(data, offset, length, path, f"data at RVA 0x{address:x}")
        return offset, min(raw_offset + boundary - virtual, len(data))

    return to_offset, optional + directory, count


def pe_exports(path, data):
    to_offset, directory, count = pe_headers(path, data)
    if count == 0:
        return set()
    rva, size = unpack("<II", data, directory, path, "export data directory")
    if not rva and not size:
        return set()
    if not rva or size < 40:
        raise AuditError(f"{path}: PE file has no export table")

    table = unpack("<IIHHIIIIIII", data, to_offset(rva, 40)[0], path, "export directory")
    function_count, name_count, functions_rva, names_rva, ordinals_rva = table[6:11]
    names = set()
    if not name_count:
        return names
    if not functions_rva or not names_rva or not ordinals_rva:
        raise AuditError(f"{path}: named PE exports require address, name and ordinal tables")
    functions_offset = to_offset(functions_rva, function_count * 4)[0]
    names_offset = to_offset(names_rva, name_count * 4)[0]
    ordinals_offset = to_offset(ordinals_rva, name_count * 2)[0]
    previous_name = None
    for index in range(name_count):
        name_rva = unpack("<I", data, names_offset + index * 4, path, "export name RVA")[0]
        offset, limit = to_offset(name_rva, 1)
        name = cstring(data, offset, limit, path, "export name", "ASCII", "strict")
        if previous_name is not None and name < previous_name:
            raise AuditError(f"{path}: PE export name pointer table is not sorted")
        previous_name = name
        ordinal = unpack("<H", data, ordinals_offset + index * 2, path, "export ordinal")[0]
        if ordinal >= function_count:
            raise AuditError(f"{path}: export ordinal {ordinal} lies outside the address table ({function_count} entries)")
        function_rva = unpack("<I", data, functions_offset + ordinal * 4, path, "export address")[0]
        if not function_rva:
            continue
        if rva <= function_rva < rva + size:
            offset, limit = to_offset(function_rva, 1)
            forwarder = cstring(data, offset, min(limit, offset + rva + size - function_rva), path, "export forwarder", "ASCII", "strict")
            module, separator, target = forwarder.partition(".")
            if not module or not separator or not target or target.startswith("#") and re.fullmatch(r"#[0-9]+", target) is None:
                raise AuditError(f"{path}: invalid export forwarder {forwarder!r}")
        names.add(name)
    return names


def pe_imports(path, data):
    to_offset, directory, count = pe_headers(path, data)
    if count < 2:
        return set()
    rva, size = unpack("<II", data, directory + 8, path, "import data directory")
    if not rva:
        return set()
    if size < 20:
        raise AuditError(f"{path}: PE import table of {size} bytes holds no import entry")
    names = set()
    for index in range(size // 20):
        entry = unpack("<IIIII", data, to_offset(rva + index * 20, 20)[0], path, "import directory entry")
        if entry == (0, 0, 0, 0, 0):
            return names
        if not entry[3]:
            raise AuditError(f"{path}: PE import entry {index} names no library")
        offset, limit = to_offset(entry[3], 1)
        names.add(cstring(data, offset, limit, path, "import library name", "ASCII", "strict"))
    raise AuditError(f"{path}: PE import table is not NUL-terminated")


LC_LOAD_WEAK_DYLIB = 0x80000018
MACHO_LOAD_DYLIB = (0xc, 0x20, LC_LOAD_WEAK_DYLIB, 0x8000001f, 0x80000023)


def macho_commands(path, data):
    magic, _, _, _, count, size, _, _ = unpack("<IiiIIIII", data, 0, path, "Mach-O header")
    if magic != 0xfeedfacf:
        raise AuditError(f"{path}: only little-endian 64-bit Mach-O is supported (magic 0x{magic:x})")
    take(data, 32, size, path, "Mach-O load commands")
    offset, end = 32, 32 + size
    for index in range(count):
        kind, length = unpack("<II", data, offset, path, f"Mach-O load command {index}")
        if length < 8 or offset + length > end:
            raise AuditError(f"{path}: Mach-O load command {index} of {length} bytes overruns the load commands")
        yield kind, offset, length
        offset += length


def macho_uleb(data, offset, end, path):
    value, shift = 0, 0
    while True:
        if offset >= end:
            raise AuditError(f"{path}: truncated uleb128 in Mach-O export trie")
        byte = data[offset]
        offset += 1
        value |= (byte & 0x7f) << shift
        if not byte & 0x80:
            return value, offset
        shift += 7
        if shift > 63:
            raise AuditError(f"{path}: uleb128 overflow in Mach-O export trie")


def macho_exports(path, data):
    tries = []
    for kind, offset, length in macho_commands(path, data):
        if kind in (0x22, 0x80000022):
            fields = 40
        elif kind == 0x80000033:
            fields = 8
        else:
            continue
        if length < fields + 8:
            raise AuditError(f"{path}: Mach-O load command 0x{kind:x} is too short for its export range")
        tries.append(unpack("<II", data, offset + fields, path, "Mach-O export offset and size"))
    tries = [trie for trie in tries if trie[1]]
    if len(tries) > 1:
        raise AuditError(f"{path}: Mach-O image has more than one export trie")
    names = set()
    if not tries:
        return names
    start, size = tries[0]
    take(data, start, size, path, "Mach-O export trie")
    end = start + size
    stack, visited = [(0, b"")], set()
    while stack:
        node, prefix = stack.pop()
        if node >= size or node in visited:
            raise AuditError(f"{path}: Mach-O export trie node 0x{node:x} is out of bounds or revisited")
        visited.add(node)
        terminal, cursor = macho_uleb(data, start + node, end, path)
        if terminal:
            names.add(prefix.decode("utf-8", "surrogateescape").removeprefix("_").split(MODULE_SUFFIX, 1)[0])
        cursor += terminal
        if cursor >= end:
            raise AuditError(f"{path}: Mach-O export trie node 0x{node:x} overruns the trie")
        children = data[cursor]
        cursor += 1
        for _ in range(children):
            label = data.find(b"\0", cursor, end)
            if label < 0:
                raise AuditError(f"{path}: unterminated label in Mach-O export trie")
            child, next_cursor = macho_uleb(data, label + 1, end, path)
            stack.append((child, prefix + data[cursor:label]))
            cursor = next_cursor
    return names


def macho_imports(path, data, available=None):
    needed = set()
    for kind, offset, length in macho_commands(path, data):
        if kind not in MACHO_LOAD_DYLIB:
            continue
        name = unpack("<I", data, offset + 8, path, "Mach-O dylib command")[0]
        if name < 24 or name >= length:
            raise AuditError(f"{path}: Mach-O dylib name offset {name} lies outside its {length}-byte command")
        library = cstring(data, offset + name, offset + length, path, "needed library name").rsplit("/", 1)[-1]
        if kind != LC_LOAD_WEAK_DYLIB or available is None or library in available:
            needed.add(library)
    return needed


def read_host_imports(path, data=None, *, available=None):
    if data is None:
        data = path.read_bytes()
    if data[:2] == b"MZ":
        return pe_imports(path, data)
    if data[:4] == b"\x7fELF":
        return elf_imports(path, data)[1]
    if data[:4] == b"\xcf\xfa\xed\xfe":
        return macho_imports(path, data, available)
    raise AuditError(f"{path}: neither ELF, PE nor Mach-O (first bytes {data[:4]!r})")


def read_exports(path, data=None):
    if data is None:
        data = path.read_bytes()
    if data[:4] == b"\x7fELF":
        return elf_exports(path, data)
    if data[:2] == b"MZ":
        return pe_exports(path, data)
    if data[:4] == b"\xcf\xfa\xed\xfe":
        return macho_exports(path, data)
    raise AuditError(f"{path}: neither ELF, PE nor Mach-O (first bytes {data[:4]!r})")


def directory_files(directory, pattern):
    path = Path(directory)
    if not path.is_dir():
        raise AuditError(f"{directory}: not a directory")
    return sorted(item for item in path.glob(pattern) if item.is_file())


def built_libraries(directories):
    exports = defaultdict(set)
    libraries = set()
    images = {}
    for directory in directories:
        files = directory_files(directory, "*.prx")
        if not files:
            raise AuditError(f"{directory}: no .prx files; pass the directory the libs target builds (build/core/libs/libs)")
        for file in files:
            data = file.read_bytes()
            digest = hashlib.sha256(data).digest()
            if file.name in images:
                previous, fingerprint = images[file.name]
                if digest != fingerprint:
                    raise AuditError(f"ambiguous built library {file.name}: {previous} and {file} have different contents")
                continue
            images[file.name] = (file, digest)
            libraries.add(file.name)
            for name in read_exports(file, data):
                exports[name].add(file.name)
    return {name: sorted(files) for name, files in exports.items()}, libraries


def built_host_dependencies(directories, *, available=None):
    """Map built .prx dependencies, PE hosts and ELF dependencies found beside their importer.

    The loader resolves these host-to-host dependencies with LoadLibrary, so a
    name with no file in --libs or --modules fails even when every game import
    is implemented. System DLLs resolve through the OS and are not reported.
    """
    direct = {}
    windows = set()
    elf = {}
    images = {}
    for directory in directories:
        files = directory_files(directory, "*.prx")
        siblings = {file.name for file in files}
        for file in files:
            data = file.read_bytes()
            digest = hashlib.sha256(data).digest()
            if file.name in images:
                previous, fingerprint = images[file.name]
                if digest != fingerprint:
                    raise AuditError(f"ambiguous built library {file.name}: {previous} and {file} have different contents")
                continue
            images[file.name] = (file, digest)
            imports = read_host_imports(file, data, available=available)
            direct[file.name] = sorted({name for name in imports if name.lower().endswith(".prx")})
            if data[:2] == b"MZ":
                windows.add(file.name)
            elif data.startswith(b"\x7fELF"):
                edges = []
                for dep in imports:
                    if dep in siblings:
                        edges.append((dep, False))
                    elif posixpath.dirname(dep) in ("$ORIGIN", "${ORIGIN}") and posixpath.basename(dep) in siblings:
                        edges.append((posixpath.basename(dep), True))
                rpath, runpath = elf_origin_paths(file, data) if edges else (False, None)
                elf[file.name] = edges, rpath, runpath
    return direct, windows, elf


def linux_reachable_hosts(elf, names, loaded=()):
    reachable = set(loaded)
    pending = deque()
    for name in names:
        if name in elf and name not in reachable:
            reachable.add(name)
            pending.append((name, False))
    while pending:
        name, inherited = pending.popleft()
        edges, rpath, runpath = elf[name]
        inherited = inherited or rpath
        search = inherited if runpath is None else runpath
        for dependency, explicit in edges:
            if dependency in reachable:
                continue
            if not explicit and not search:
                return set(loaded)
            reachable.add(dependency)
            pending.append((dependency, inherited))
    return reachable


def linux_module_hosts(path, app, dependencies, module_imports, modules, converted):
    stem = path.name.removesuffix(".registry.json")
    if app is None:
        candidates = (module_registry_name(name) for name in module_imports)
        module = max((name for name in candidates if stem.endswith("." + name)), key=len, default=None)
        if not module:
            return dependencies.get(needed_registry_path(path), ())
    else:
        module = stem.removeprefix(app.name.removesuffix(".registry.json") + ".")
    prefix = stem.removesuffix(module)
    pending = deque([module])
    seen = {module}
    hosts = []
    while pending:
        output = pending.popleft()
        if output in converted:
            files = converted.pop(output)
            if len(files) != 1 or output in module_imports:
                raise AuditError(f"ambiguous guest module {output}")
            image, = files
            module_imports[output] = ([], elf_imports(image, image.read_bytes())[1])
        name = output
        if output not in module_imports:
            name = output.removesuffix(".guest.prx")
            companion = path.with_name(prefix + output + ".needed.json")
            hosts.extend(dependencies.get(companion, ()))
        for dependency in module_imports.get(name, ((), ()))[1]:
            target = origin_name(dependency)
            if target.removesuffix(".guest.prx") not in modules.files:
                target = modules.named(target) or modules.declared(target)
            if target is None:
                if name == output:
                    hosts.append(dependency)
                continue
            child = module_registry_name(target)
            if child not in seen:
                seen.add(child)
                pending.append(child)
    return hosts


def linux_registry_imports(registries, dependencies, elf, exports, modules, module_imports, linux_output):
    converted = defaultdict(list)
    if linux_output is not None:
        module_imports = module_imports.copy()
        for image in linux_output.rglob("*.guest.prx"):
            converted[image.name].append(image)
    directories = {parent: Path(os.path.realpath(parent)) for parent in {path.parent for path, _ in registries}}
    dependencies = {directories[path.parent] / path.name: names for path, names in dependencies.items()}
    startup = {}
    for original, _ in registries:
        if not original.name.endswith(".guest.prx.registry.json"):
            path = directories[original.parent] / original.name
            startup[path] = linux_reachable_hosts(elf, dependencies.get(needed_registry_path(path), ()))
    for original, entries in registries:
        path = directories[original.parent] / original.name
        if path in startup:
            hosts = startup[path]
        elif not any(nid in exports and library in modules for nid, library, *_ in entries if library):
            hosts = ()
        else:
            parents = (app for app in startup if app.parent == path.parent
                       and path.name.startswith(app.name.removesuffix(".registry.json") + "."))
            app = max(parents, key=lambda p: len(p.name), default=None)
            names = linux_module_hosts(path, app, dependencies, module_imports, modules, converted)
            hosts = linux_reachable_hosts(elf, names, startup.get(app, ()))
        scoped = []
        for nid, library, weak, lookup, guest, _ in registry_imports(entries):
            providers = None
            if library and library in modules:
                providers = tuple(host for host in exports.get(nid, ()) if host in hosts)
            scoped.append((nid, library, weak, lookup, guest, providers))
        yield original, scoped


def audit_host_dependencies(direct, libraries, modules, windows=()):
    """Walk host imports transitively; list each missing library with its chain."""
    available = set(libraries) | set(modules)
    folded = defaultdict(set)
    for name in available:
        folded[name.lower()].add(name)
    missing = []
    for root in sorted(direct):
        expanded = set()
        stack = [(name, [root, name]) for name in reversed(direct[root])]
        while stack:
            name, chain = stack.pop()
            if origin_name(chain[-2]) in windows:
                matches = folded.get(origin_name(name).lower(), ())
                if len(matches) > 1:
                    raise AuditError(f"ambiguous Windows host library {name}: {', '.join(sorted(matches))}")
                name = next(iter(matches), name)
                chain[-1] = name
            if origin_name(name) not in available:
                missing.append({"importer": root, "chain": chain})
            elif origin_name(name) in direct and origin_name(name) not in expanded and name not in chain[1:-1]:
                expanded.add(origin_name(name))
                for dependency in reversed(direct[origin_name(name)]):
                    if dependency in chain:
                        continue
                    stack.append((dependency, chain + [dependency]))
    return sorted(missing, key=lambda entry: (entry["importer"], entry["chain"]))


def module_files(directory):
    for file in directory_files(directory, "*"):
        with file.open("rb") as handle:
            magic = handle.read(4)
        if magic == b"\x7fELF" or ((magic.startswith(b"MZ") or magic == b"\xcf\xfa\xed\xfe") and file.name.endswith(".guest.prx")):
            yield file
        elif (file.suffix.lower() in (".prx", ".sprx", ".suprx", ".debug_prx", ".elf")
              or magic.startswith(b"MZ")
              or magic in (b"\x4f\x15\x3d\x1d", b"\x54\x14\xf5\xee")):
            raise AuditError(f"{file}: expected ELF module (first bytes {magic!r})")


def backup_copy(copy, original, identities):
    """Whether the relinker skips one module file as a backup copy of another in its directory: its name extends the
    other's, and they share a SONAME or, when neither has one, the module names they declare."""
    if len(original) >= len(copy) or not copy.startswith(original):
        return False
    (soname, declared), (other_soname, other_declared) = identities[copy], identities[original]
    if soname or other_soname:
        return soname == other_soname
    return bool(declared) and declared == other_declared


def read_modules(directories, *, unverified_macho=None, macho_guest_exports=None):
    windows_exports = {}
    imports = {}
    exports = defaultdict(set)
    images = {}
    identities = {}
    identified = set()
    for directory in directories:
        present = []
        for file in module_files(directory):
            data = file.read_bytes()
            digest = hashlib.sha256(data).digest()
            present.append(file.name)
            if file.name in images:
                previous, fingerprint = images[file.name]
                if digest != fingerprint:
                    raise AuditError(f"ambiguous guest module {file.name}: {previous} and {file} have different contents")
                continue
            images[file.name] = (file, digest)
            is_pe = data.startswith(b"MZ")
            if is_pe:
                imports[file.name] = ([], [])
                names = pe_exports(file, data)
                identities[file.name] = (None, ())
            elif data.startswith(b"\xcf\xfa\xed\xfe"):
                imports[file.name] = ([], [])
                names = macho_exports(file, data)
                identities[file.name] = (None, ())
                if unverified_macho is not None:
                    unverified_macho.add(file.name)
                if macho_guest_exports is not None:
                    macho_guest_exports[file.name] = names
            else:
                symbols, needed = elf_imports(file, data)
                imports[file.name] = (sorted(symbols.items()), list(needed))
                names = elf_exports(file, data)
                identities[file.name] = elf_module_identity(file, data)
            if is_pe:
                windows_exports[file.name] = names
            for name in names:
                exports[name.split(MODULE_SUFFIX, 1)[0]].add(file.name)
        identified.update(name for name in present if not any(backup_copy(name, original, identities) for original in present))
    return imports, {name: sorted(files) for name, files in exports.items()}, windows_exports, {name: identities[name] for name in sorted(identified)}


def module_registry_name(module):
    return module if module.endswith(".guest.prx") else module + ".guest.prx"


def modules_with_registries(registries, modules):
    stems = {path.name.removesuffix(".registry.json") for path in registries}
    return {module for module in modules if any(stem + "." + module_registry_name(module) in stems for stem in stems)}


def nids_of(name, aliases):
    if name in aliases:
        return aliases[name]
    return {nid_names.compute_nid(nid_names.strip_nid_postfix(name))}


def hashed_nid(symbol):
    try:
        return nid_names.compute_nid(symbol)
    except UnicodeEncodeError:
        return symbol


def _is_qualified(text, pos):
    end = pos
    while end > 0 and text[end - 1].isspace():
        end -= 1
    if end == 0:
        return False
    character = text[end - 1]
    if character == ".":
        return True
    if character == ">":
        return end >= 2 and text[end - 2] == "-"
    if character == ":" and end >= 2 and text[end - 2] == ":":
        index = end - 2
        while index > 0 and text[index - 1].isspace():
            index -= 1
        if index == 0:
            return False
        if text[index - 1] == ">":
            return True
        word_end = index
        while index > 0 and (text[index - 1].isalnum() or text[index - 1] == "_"):
            index -= 1
        return index < word_end and text[index:word_end] not in _QUALIFIED_KEYWORDS
    return False


def _iter_top_level_statements(body):
    braces, parens, start = 0, 0, 1
    limit = len(body) - 1
    if limit > 1:
        for match in _STATEMENT_DELIM.finditer(body, 1, limit):
            character = match.group()
            if character == "(" or character == "[":
                parens += 1
            elif character == ")" or character == "]":
                parens -= 1
            elif character == "{":
                braces += 1
            elif character == "}":
                braces -= 1
                if not braces and not parens:
                    end = match.end()
                    yield start, body[start:end]
                    start = end
            elif not braces and not parens:
                end = match.end()
                yield start, body[start:end]
                start = end
    yield start, body[start:-1]


def top_level_statements(body):
    return list(_iter_top_level_statements(body))


def function_exit(body):
    if "return" not in body and "goto" not in body:
        return False
    for _, statement in _iter_top_level_statements(body):
        if "return" not in statement and "goto" not in statement:
            continue
        depth, end, capture_depth, callable_scope = 0, 0, 0, False
        for match in FLOW_TOKEN.finditer(statement):
            if match.start() < end:
                continue
            token = match.group()
            if token == "[":
                before = statement[:match.start()].rstrip()
                if not depth and not statement.startswith("[[", match.start()) and (
                        not before or before[-1] in "=({,:;?!~&|+-*/%^<>" or before.endswith("]]")
                        or _LAMBDA_BEFORE.search(before)):
                    capture_depth = depth + 1
                depth += 1
            elif token == "(":
                depth += 1
            elif token in (")", "]"):
                if token == "]" and depth == capture_depth:
                    callable_scope = True
                    capture_depth = 0
                depth -= 1
            elif token == "{":
                end = progress.body_end(statement, match.start()) + 1
                statement_expression = depth and statement[:match.start()].rstrip().endswith("(")
                if not callable_scope and (not depth or statement_expression) and function_exit(statement[match.start():end]):
                    return True
            elif not depth:
                if EXIT.fullmatch(token):
                    return True
                callable_scope = callable_scope or token in ("class", "struct", "union")
    return False


def branch_variants(body):
    if "#" not in body:
        return iter((body,))
    root = []
    lists, groups = [root], []
    position = 0
    for directive in PREPROCESSOR_LINE.finditer(body):
        lists[-1].append(body[position:directive.start()])
        position = directive.end()
        kind = directive.group(1)
        if kind in ("if", "ifdef", "ifndef"):
            group = {"alternatives": [[]], "default": False}
            lists[-1].append(group)
            groups.append(group)
            lists.append(group["alternatives"][-1])
            continue
        if not groups:
            raise AuditError(f"#{kind} without a matching #if")
        group = groups[-1]
        lists.pop()
        if kind == "endif":
            if not group["default"]:
                group["alternatives"].append([])
            groups.pop()
            continue
        group["default"] = group["default"] or kind == "else"
        group["alternatives"].append([])
        lists.append(group["alternatives"][-1])
    if groups:
        raise AuditError("#if without a matching #endif")
    root.append(body[position:])

    def choices(item):
        if isinstance(item, str):
            return iter((item,))
        return (choice for alternative in item["alternatives"] for choice in expand(alternative))

    def expand(items):
        iterators = [choices(item) for item in items]
        values = [next(iterator) for iterator in iterators]
        while True:
            yield "".join(values)
            index = len(items) - 1
            while index >= 0:
                try:
                    values[index] = next(iterators[index])
                    break
                except StopIteration:
                    iterators[index] = choices(items[index])
                    values[index] = next(iterators[index])
                    index -= 1
            if index < 0:
                return

    def limited(variants):
        for count, variant in enumerate(variants, 1):
            if count > BRANCH_VARIANT_LIMIT:
                raise AuditError(f"more than {BRANCH_VARIANT_LIMIT} preprocessor branch combinations in one function")
            yield variant

    return limited(expand(root))


def variant_calls(body):
    return (unconditional_calls(variant) for variant in branch_variants(body))


def unconditional_calls(body):
    names = set()
    if "(" not in body:
        return names
    has_exit = "return" in body or "goto" in body
    for offset, statement in _iter_top_level_statements(body):
        block = statement.strip()
        if block.startswith("{") and block.endswith("}"):
            names |= unconditional_calls(block)
        elif "(" in statement and not (CONDITIONAL.match(block) or BRANCHING.search(statement)):
            has_brace = "{" in statement or "}" in statement
            for call in progress.CALL.finditer(statement):
                if (not has_brace or statement.count("{", 0, call.start()) == statement.count("}", 0, call.start())) and not _is_qualified(body, offset + call.start()):
                    names.add(call.group(1))
        if has_exit and function_exit("{" + statement + "}"):
            break
    return names


def _calls_any_unconditionally(body, calls):
    if "(" not in body or not any(call_name in body for call_name in calls):
        return False
    has_exit = "return" in body or "goto" in body
    for offset, statement in _iter_top_level_statements(body):
        block = statement.strip()
        if block.startswith("{") and block.endswith("}"):
            if _calls_any_unconditionally(block, calls):
                return True
        elif "(" in statement and not (CONDITIONAL.match(block) or BRANCHING.search(statement)):
            has_brace = "{" in statement or "}" in statement
            for call in progress.CALL.finditer(statement):
                if call.group(1) in calls and (not has_brace or statement.count("{", 0, call.start()) == statement.count("}", 0, call.start())) and not _is_qualified(body, offset + call.start()):
                    return True
        if has_exit and function_exit("{" + statement + "}"):
            break
    return False


def _iter_stub_wrappers(text):
    if "(" not in text or "{" not in text:
        return
    position = 0
    for candidate in _WRAPPER_CANDIDATE.finditer(text):
        end = candidate.end()
        if end <= position:
            continue
        param_end = candidate.start()
        bound = max(position, text.rfind(";", position, param_end) + 1, text.rfind("{", position, param_end) + 1)
        if bound == 0 or text[bound - 1] == "\n":
            search_start = bound
        else:
            newline = text.find("\n", bound, param_end)
            if newline < 0:
                continue
            search_start = newline + 1
        if "(" not in text[search_start:param_end]:
            continue
        match = progress.STUB_WRAPPER.search(text, search_start, end)
        if match is not None:
            yield match
            position = match.end()


def always_stub_calls(text):
    if progress.STUB not in text:
        return {progress.STUB}
    wrapper_bodies = {}
    raw_targets = {}
    for match in _iter_stub_wrappers(text):
        name = match.group(1)
        open_brace = match.end() - 1
        close_brace = progress.body_end(text, open_brace)
        body_inner = text[open_brace:close_brace]
        wrapper_bodies.setdefault(name, []).append(text[open_brace:close_brace + 1])
        if "(" in body_inner:
            raw_targets.setdefault(name, set()).update(call.group(1) for call in progress.CALL.finditer(body_inner))
    possible = {progress.STUB}
    while True:
        found = {name for name, targets in raw_targets.items() if name not in possible and targets & possible}
        if not found:
            break
        possible |= found
    helpers = {}
    for name, bodies in wrapper_bodies.items():
        if name not in possible:
            continue
        variants = []
        for targets in itertools.chain.from_iterable([variant_calls(body) for body in bodies]):
            if not targets & possible:
                break
            variants.append(targets)
        else:
            helpers[name] = variants
    calls = {progress.STUB}
    while True:
        found = {name for name, bodies in helpers.items() if name not in calls and all(targets & calls for targets in bodies)}
        if not found:
            return calls
        calls |= found


def _library_cpp_sources(library):
    paths = []
    case_insensitive = os.name == "nt"
    stack = [os.fspath(library)]
    while stack:
        current = stack.pop()
        with os.scandir(current) as entries:
            for entry in entries:
                if entry.is_dir(follow_symlinks=False):
                    if entry.name != "tests":
                        stack.append(entry.path)
                elif (entry.name.lower().endswith(".cpp") if case_insensitive else entry.name.endswith(".cpp")) and entry.is_file():
                    paths.append(entry.path)
    paths.sort()
    return (Path(path).read_text(encoding="utf-8", errors="ignore") for path in paths)


def conditional_stubs(library):
    conditional = set()
    for raw in _library_cpp_sources(library):
        if "APS5_VABI" not in raw and progress.STUB not in raw and "\\\n" not in raw and "\\\r\n" not in raw:
            continue
        text = progress.code(raw)
        if "APS5_VABI" not in text:
            if progress.STUB in text:
                always_stub_calls(text)
            continue
        matches = [(match.group(1), match.end() - 1) for match in progress.DEFINITION.finditer(text)]
        if not matches:
            if progress.STUB in text:
                always_stub_calls(text)
            continue
        calls = always_stub_calls(text)
        for name, open_brace in matches:
            body = text[open_brace:progress.body_end(text, open_brace) + 1]
            if "#" not in body:
                if not _calls_any_unconditionally(body, calls):
                    conditional.add(name)
            elif not all(_calls_any_unconditionally(variant, calls) for variant in branch_variants(body)):
                conditional.add(name)
    return conditional


def source_stubs(source):
    return source_stub_classes(source)[0]


def source_stub_classes(source):
    if not Path(source).is_dir():
        raise AuditError(f"{source}: not a directory")
    stubs = {}
    partial = set()
    shared = {}
    done_by_library = {}
    libraries = sorted(item for item in Path(source).iterdir() if item.is_dir())
    library_groups = {}
    if Path(source) == progress.PRX:
        library_groups = {g["name"]: g for g in progress.collect_libraries()["groups"]}
    for library in libraries:
        aliases = {}
        for file in nid_names.source_files(library):
            for nid, name in nid_names.source_aliases(file.read_text(encoding="utf-8-sig", errors="ignore")):
                aliases.setdefault(name, set()).add(nid)
        group = library_groups.get(library.name) or progress.scan_library(library)
        shared[library.name] = progress.shared_source_owners(library)
        done = {nid for name in group["done_names"] for nid in nids_of(name, aliases)}
        done_by_library[library.name] = done
        conditional = conditional_stubs(library) if group["todo_names"] else set()
        for name in group["todo_names"]:
            for nid in nids_of(name, aliases) - done:
                stubs.setdefault((library.name + ".prx", nid), name)
                if name in conditional:
                    partial.add((library.name + ".prx", nid))
    resolved = set()

    def inherit(library, chain):
        if library in chain:
            raise AuditError(f"{source}: shared source cycle: {' -> '.join(chain + [library])}")
        if library in resolved:
            return
        for owner in shared[library]:
            inherit(owner, chain + [library])
            done_by_library[library].update(done_by_library[owner])
            for (provider, nid), name in list(stubs.items()):
                if provider == owner + ".prx":
                    key = (library + ".prx", nid)
                    stubs.setdefault(key, name)
                    if (provider, nid) in partial:
                        partial.add(key)
        resolved.add(library)

    for library in shared:
        inherit(library, [])
    for library, done in done_by_library.items():
        for nid in done:
            key = (library + ".prx", nid)
            stubs.pop(key, None)
            partial.discard(key)
    return stubs, partial


def unique_json_keys(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate JSON key {key!r}")
        result[key] = value
    return result


def read_registry(path):
    try:
        entries = json.loads(Path(path).read_text(encoding="utf-8-sig"), object_pairs_hook=unique_json_keys)
    except (OSError, UnicodeDecodeError, ValueError, RecursionError) as error:
        raise AuditError(f"{path}: cannot read registry: {error}") from error
    if not isinstance(entries, list):
        raise AuditError(f"{path}: a registry is a JSON list, got {type(entries).__name__}")
    imports = []
    for index, entry in enumerate(entries):
        if not isinstance(entry, dict) or not isinstance(entry.get("nid"), str) or not isinstance(entry.get("library"), str):
            raise AuditError(f"{path}: entry {index} needs string fields 'nid' and 'library': {entry!r}")
        nid = entry["nid"].split("#", 1)[0]
        if not nid or any(character.isspace() or ord(character) < 32 or ord(character) == 127 or 0xD800 <= ord(character) <= 0xDFFF for character in nid):
            raise AuditError(f"{path}: entry {index} has an invalid import symbol {entry['nid']!r}")
        weak = entry.get("weak", False)
        if not isinstance(weak, bool):
            raise AuditError(f"{path}: entry {index} needs a boolean 'weak' field")
        item = (nid, entry["library"], weak)
        if "linuxLookup" in entry:
            lookup = entry["linuxLookup"]
            if entry["library"] or nid != entry["nid"] or lookup not in (nid, hashed_nid(nid)):
                raise AuditError(f"{path}: entry {index} has an invalid linuxLookup")
            item += (lookup,)
        if "guestLibcFallback" in entry:
            guest = entry["guestLibcFallback"]
            if (entry["library"] not in {"libSceLibcInternal" + suffix for suffix in MODULE_FILE_SUFFIXES}
                    or not isinstance(guest, str) or not guest.isprintable() or not guest.endswith(".guest.prx")
                    or guest == ".guest.prx" or any(c in guest for c in "/\\:")):
                raise AuditError(f"{path}: entry {index} has an invalid guestLibcFallback")
            item += (None, guest)
        imports.append(item)
    return imports


def registry_imports(imports):
    for entry in imports:
        yield entry + (None,) * (6 - len(entry))


def needed_registry_path(path):
    return path.with_name(path.name.removesuffix(".registry.json") + ".needed.json")


def read_needed_registry(path):
    try:
        libraries = json.loads(path.read_text(encoding="utf-8-sig"))
    except (OSError, UnicodeDecodeError, json.JSONDecodeError, RecursionError) as error:
        raise AuditError(f"{path}: cannot read needed libraries: {error}") from error
    if not isinstance(libraries, list) or any(not isinstance(library, str) or not library for library in libraries):
        raise AuditError(f"{path}: needed libraries must be a JSON list of nonempty strings")
    return libraries


def check_conservation(references, records):
    classified = sum(record["references"] for record in records)
    unknown = sorted({record["class"] for record in records} - set(CLASSES))
    if classified != references or unknown:
        raise AuditError(f"conservation failed: {references} references in, {classified} classified, unknown classes {unknown}")


def origin_name(name):
    if isinstance(name, str) and name.startswith(("$ORIGIN/", "${ORIGIN}/")):
        return posixpath.basename(posixpath.normpath(name.split("/", 1)[1]))
    return name


MODULE_FILE_SUFFIXES = (".debug_prx", ".suprx", ".sprx", ".prx")


def module_stem(name, fold):
    if fold:
        name = name.lower()
    for suffix in MODULE_FILE_SUFFIXES:
        if len(name) > len(suffix) and name.endswith(suffix):
            return name[:-len(suffix)]
    return None


class ModuleNames(set):
    """Title module names, matched like the relinker: by file name or SONAME, then by the name without its .prx, .sprx,
    .suprx or .debug_prx suffix, then by a module name the file declares. File names ignore case for Windows output;
    a SONAME and a declared name never do, and one that belongs to more than one module matches nothing. identities
    maps a module file to its SONAME and declared names."""

    def __init__(self, names=(), fold=False, identities=None):
        super().__init__(names)
        self.fold = fold
        self.files = {name.lower() if fold else name for name in self}
        self.stems = {stem for name in self if (stem := module_stem(name, fold)) is not None}
        self.sonames = defaultdict(set)
        self.declarations = defaultdict(set)
        for module, (soname, declared) in (identities or {}).items():
            if soname:
                self.sonames[soname].add(module)
            for name in declared:
                self.declarations[name].add(module)

    def named(self, library):
        """The only module whose SONAME is exactly this library, or None."""
        modules = self.sonames.get(origin_name(library), ())
        return next(iter(modules)) if len(modules) == 1 else None

    def declared(self, library):
        """The only module that declares this library, with or without its module suffix, as a module name, or None; a
        library that is the SONAME of more than one module has none."""
        library = origin_name(library)
        if len(self.sonames.get(library, ())) > 1:
            return None
        stem = next((library[:-len(suffix)] for suffix in MODULE_FILE_SUFFIXES if library.endswith(suffix)), library)
        modules = self.declarations.get(library, set()) | self.declarations.get(stem, set())
        return next(iter(modules)) if len(modules) == 1 else None

    def has_file(self, library):
        """Whether a module's file name, with or without its module suffix, is this library."""
        if not isinstance(library, str):
            return False
        library = origin_name(library)
        filename = library.lower() if self.fold else library
        return filename in self.files or module_stem(library, self.fold) in self.stems

    def __contains__(self, library):
        return self.has_file(library) or isinstance(library, str) and (self.named(library) is not None or self.declared(library) is not None)


def classify(nid, library, providers, stubs, guest_providers, partial=frozenset()):
    if guest_providers:
        return "module" if library else "implemented"
    if not providers:
        return "absent"
    if all((provider, nid) in stubs for provider in providers):
        return "partial" if any((provider, nid) in partial for provider in providers) else "stub"
    return "implemented"


def paired_guest_images(modules, module_files, converted_exports):
    """Match original module filenames to unique converted output filenames."""
    fold = getattr(modules, "fold", False)
    filenames = defaultdict(list)
    for name in module_files:
        filenames[name.lower() if fold else name].append(name)
    pairs = {}
    for key, originals in filenames.items():
        if len(originals) != 1 or key.endswith(".guest.prx") or originals[0] in converted_exports:
            continue
        converted = filenames.get(module_registry_name(key), ())
        if len(converted) == 1 and converted[0] in converted_exports:
            pairs[originals[0]] = converted[0]
    return pairs


def audit(imports, exports, stubs, libraries, modules, module_imports=None, module_exports=None, *, needed_libraries=(), windows_libraries=(), windows_exports=None, macho_guest_exports=None, partial=frozenset()):
    windows_exports = windows_exports or {}
    corresponding_pe = paired_guest_images(modules, module_imports or (), windows_exports) if windows_libraries and windows_exports else {}
    corresponding_macho = paired_guest_images(modules, module_imports or (), macho_guest_exports or {})
    windows_names = {}
    for library in windows_libraries:
        windows_names.setdefault(library.casefold(), set()).add(library)

    def system_library(name):
        if name:
            if name == "libSceUsbd.so":
                name = "libSceUsbd.prx"
            if name in tuple("libSceGnmDriver_padebug" + suffix for suffix in (".prx", ".sprx", ".suprx", ".debug_prx")):
                name = "libSceGnmDriver.prx"
            if name in tuple("libSceSsl2" + suffix for suffix in (".prx", ".sprx", ".suprx", ".debug_prx")):
                name = "libSceSsl.prx"
            for suffix in (".sprx", ".suprx", ".debug_prx"):
                if name.endswith(suffix):
                    normalized = name[:-len(suffix)] + ".prx"
                    candidates = windows_names.get(normalized.casefold(), ())
                    if normalized in candidates:
                        return normalized
                    if len(candidates) == 1:
                        return next(iter(candidates))
                    if normalized in libraries:
                        return normalized
            if name.casefold().endswith(".prx"):
                normalized = name[:-4] + ".prx"
                candidates = windows_names.get(normalized.casefold(), ())
                if normalized in candidates:
                    return normalized
                if len(candidates) == 1:
                    return next(iter(candidates))
        return name

    def available(name):
        return name in modules or system_library(name) in libraries

    def needed_name(name):
        if name == "libSceUsbd.so":
            return "libSceUsbd.prx"
        for suffix in (".sprx", ".suprx", ".debug_prx"):
            if name.endswith(suffix):
                return name[:-len(suffix)] + ".prx"
        return name

    listed = {needed_name(name) for name in needed_libraries}
    host_libc = system_library("libc.prx")
    windows_libc = host_libc in windows_libraries
    host_libc_follows = "libSceLibcInternal.prx" in listed and "libSceLibcInternal.prx" not in modules
    searched = None
    if windows_libraries and listed:
        kernel_family = {"libkernel.prx", "libkernel_sys.prx", "libkernel_web.prx"}
        if listed & kernel_family:
            listed |= kernel_family
            host_libc_follows = host_libc_follows or windows_libc
        if listed & (kernel_family | {"libSceLibcInternal.prx"}):
            listed.add("libc.prx")
        searched = {system_library(name) for name in listed}

    def outside_host_search(library, nid, hosts):
        if searched is None or not hosts or nid == TLS_GET_ADDR_NID:
            return False
        owner = system_library(library)
        name = needed_name(library)
        if owner not in searched or owner not in windows_libraries or name == "libSceLibcInternal.prx":
            return False
        allowed = {owner, system_library("libc.prx")}
        if name in kernel_family:
            allowed.update(system_library(name) for name in kernel_family)
        return allowed.isdisjoint(hosts) and all(provider in windows_libraries for provider in hosts)

    guest_names = {}
    for provider in modules:
        names = {provider, provider.removesuffix(".guest.prx")}
        guest_names[provider] = ModuleNames(names, fold=getattr(modules, "fold", False))
    named = getattr(modules, "named", lambda name: None)
    declared = getattr(modules, "declared", lambda name: None)
    has_file = getattr(modules, "has_file", modules.__contains__)

    def in_modules(record):
        """A record with a guest libc fallback names a library the relinker treated as a host: only a file name matches it."""
        return has_file(record["library"]) if "guest_libc_fallback" in record else record["library"] in modules

    def file_matches(name):
        filename = name.lower() if getattr(modules, "fold", False) else name
        return {provider for provider, names in guest_names.items() if filename in names.files}

    def guest_matches(name, identity=True):
        name = origin_name(name)
        module = named(name) if identity else None
        if module is not None:
            own = file_matches(module)
            if all(provider in own for provider in guest_names if name in (provider, provider.removesuffix(".guest.prx"))):
                return own
        stem = module_stem(name, getattr(modules, "fold", False))
        exact = file_matches(name) or {provider for provider, names in guest_names.items() if stem in names.stems}
        module = None if exact or not identity else declared(name)
        return exact if module is None else file_matches(module)

    def resolve(symbol, record):
        library = record["library"]
        hosts = exports.get(symbol, [])
        if "linux_lookup" in record:
            return hosts, []
        guests = (module_exports or {}).get(symbol, [])
        if corresponding_pe or corresponding_macho:
            exporting_guests = set(guests)
            pairs = corresponding_pe | corresponding_macho
            guests = [provider for provider in guests if provider not in pairs or pairs[provider] in exporting_guests]
        if library:
            guest = record.get("guest_libc_fallback")
            if guest and searched and not in_modules(record):
                internal, libc = system_library(library), system_library("libc.prx")
                if internal in searched and internal in windows_libraries and libc in windows_libraries:
                    for host in (internal, libc):
                        if host in hosts:
                            return [host], []
                    if symbol == record["nid"] and symbol in windows_exports.get(guest, ()):
                        return [guest], [guest]
                    return [], []
            selected = guest_matches(library, guest is None)
            guests = [provider for provider in guests if provider in selected]
            if in_modules(record):
                fallback = host_libc_follows and not guests and needed_name(library) == "libc.prx"
                if "_linux_hosts" in record:
                    hosts = record["_linux_hosts"] if not guests and symbol == record["nid"] else []
                else:
                    hosts = [host_libc] if fallback and host_libc in hosts else []
            elif searched is not None and windows_libc and host_libc in hosts and "libc.prx" not in listed:
                owner = system_library(library)
                if owner != host_libc and owner in searched and owner in windows_libraries:
                    record["unsearched_providers"] = [host_libc]
                    hosts = [provider for provider in hosts if provider != host_libc]
        elif hosts:
            module = record.get("module")
            if searched is not None and not module:
                unsearched = [provider for provider in hosts if provider in windows_libraries and provider not in searched]
                record["unsearched_providers"] = sorted(set(record["unsearched_providers"]) | set(unsearched))
                hosts = [provider for provider in hosts if provider not in unsearched]
            else:
                needed = (module_imports or {})[module][1] if module else needed_libraries
                selected = {provider for name in needed for provider in guest_matches(name)}
                guests = [provider for provider in guests if provider == module or provider in selected]
        if library and not selected and outside_host_search(library, record["nid"], hosts):
            record["unsearched_providers"] = sorted(set(record["unsearched_providers"]) | set(hosts))
            hosts = []
        return sorted(set(hosts) | set(guests)), guests

    records = {}
    for nid, library, weak, lookup, guest, hosts in registry_imports(imports):
        record = records.setdefault((nid, library, lookup, guest, hosts), {"nid": nid, "library": library, "references": 0, "weak": weak})
        if hosts is not None:
            record["_linux_hosts"] = hosts
        if lookup:
            record["linux_lookup"] = lookup
        if guest:
            record["guest_libc_fallback"] = guest
        record["references"] += 1
        record["weak"] = record["weak"] and weak
    for module, (symbols, needed) in (module_imports or {}).items():
        for nid, weak in symbols:
            record = records.setdefault((nid, None, module), {"nid": nid, "library": None, "module": module, "references": 0, "weak": weak})
            record["references"] += 1
            record["weak"] = record["weak"] and weak
    for record in records.values():
        nid, library = record["nid"], record["library"]
        record["unsearched_providers"] = []
        resolved_nid = record.get("linux_lookup", nid)
        providers, guest_providers = resolve(resolved_nid, record)
        if not providers and "linux_lookup" not in record:
            resolved_nid = hashed_nid(nid)
            providers, guest_providers = resolve(resolved_nid, record)
        host_fallback = windows_libc and in_modules(record) and not guest_providers and host_libc in providers
        pe_guest = bool(windows_libraries) and bool(guest_providers) and all(
            provider in windows_exports or provider in corresponding_pe for provider in guest_providers
        )
        macho_guest = bool(guest_providers) and all(
            provider in (macho_guest_exports or {}) or provider in corresponding_macho for provider in guest_providers
        )
        record["symbol_mismatch"] = ((bool(library) or ("module" in record and macho_guest)) and bool(providers) and resolved_nid != nid
                                     and ("_linux_hosts" in record or not in_modules(record) or host_fallback or pe_guest or macho_guest))
        named_host = system_library(library)
        selected = [named_host] if named_host in windows_libraries and named_host in providers else providers
        if host_fallback and ("libc.prx", resolved_nid) in stubs:
            selected = ["libc.prx"]
        kind = classify(resolved_nid, library, selected, stubs, guest_providers, partial)
        record["class"] = kind
        record["providers"] = providers
        if kind != "absent":
            record["unsearched_providers"] = []
        record["library_mismatch"] = kind in ("implemented", "partial", "stub") and bool(library) and named_host not in providers and "libc.prx" not in providers
        record["name"] = next((stubs[(provider, resolved_nid)] for provider in selected if (provider, resolved_nid) in stubs), None) if kind in ("partial", "stub") else None
    ordered = sorted(records.values(), key=lambda record: (record["class"], record["library"] or "", record.get("module") or "", record["nid"]))
    check_conservation(len(imports) + sum(len(symbols) for symbols, _ in (module_imports or {}).values()), ordered)
    missing = defaultdict(int)
    for library in needed_libraries:
        if not available(library):
            missing[library] = 0
    for record in ordered:
        library = record["library"]
        if library and not available(library):
            missing[library] += 1
    unresolved = {record["module"] for record in ordered if record["class"] == "absent" and "module" in record}
    for module, (_, needed) in (module_imports or {}).items():
        for library in needed:
            if module.endswith(".guest.prx") and library == "ld-linux-x86-64.so.2":
                continue
            if not available(library):
                missing[library] += module in unresolved
    return ordered, dict(sorted(missing.items()))


def current_stop(imports, records):
    """The first import the loader cannot resolve, in registry order; a weak import resolves to null instead."""
    classes = {(record["nid"], record["library"], record.get("linux_lookup"), record.get("guest_libc_fallback"),
                record.get("_linux_hosts")): record for record in records}
    for nid, library, weak, lookup, guest, hosts in registry_imports(imports):
        if weak:
            continue
        record = classes.get((nid, library, lookup, guest, hosts))
        if record is not None and (record["class"] == "absent" or record["symbol_mismatch"]):
            return record
    return None


def load_names(path):
    if not Path(path).is_file():
        raise AuditError(f"{path}: names file not found; the audit never downloads one (see tools/nid_names.py for the source)")
    try:
        return nid_names.load_db(Path(path))
    except ValueError as error:
        raise AuditError(str(error)) from error


def attach_names(records, names):
    for record in records:
        if record["name"] is None and record["class"] == "absent" and record["nid"] in names:
            name = names[record["nid"]]
            record["name"] = name
            record["name_verified"] = nid_names.compute_nid(name) == record["nid"]


def windows_extended_path(path):
    if os.fspath(path).startswith(("\\\\?\\", "\\\\.\\")):
        return os.fspath(path)
    absolute = os.path.abspath(path).replace("/", "\\")
    if absolute.startswith("\\\\"):
        return "\\\\?\\UNC\\" + absolute[2:]
    return "\\\\?\\" + absolute


def write_json(path, result):
    if path.is_dir():
        raise AuditError(f"{path}: JSON output is a directory")
    destination = Path(os.path.realpath(path))
    if destination.is_symlink():
        raise AuditError(f"{path}: JSON output is a symbolic link loop")
    with tempfile.TemporaryDirectory(dir=destination.parent, prefix=".import-audit-") as directory:
        temporary = Path(directory) / "report.json"
        try:
            temporary.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
            if destination.exists():
                temporary.chmod(destination.stat().st_mode & 0o7777)
            if os.name == "nt":
                os.replace(windows_extended_path(temporary), windows_extended_path(destination))
            else:
                temporary.replace(destination)
        finally:
            if temporary.exists():
                temporary.chmod(0o600)
            temporary.unlink(missing_ok=True)


def git_stamp(source=ROOT):
    try:
        commit = subprocess.run(["git", "-C", str(source), "rev-parse", "HEAD"], capture_output=True, text=True, encoding="utf-8", errors="replace", check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return None, None
    try:
        dirty = bool(subprocess.run(["git", "-C", str(source), "status", "--porcelain"], capture_output=True, text=True, encoding="utf-8", errors="replace", check=True).stdout.strip())
    except (OSError, subprocess.CalledProcessError):
        dirty = None
    return commit, dirty


def summarize(records, references, missing, missing_hosts=()):
    counts = {kind: sum(1 for record in records if record["class"] == kind) for kind in CLASSES}
    by_references = {kind: sum(record["references"] for record in records if record["class"] == kind) for kind in CLASSES}
    unsearched = defaultdict(int)
    for record in records:
        for provider in record["unsearched_providers"]:
            unsearched[provider] += 1
    return {
        "references": references,
        "unique_imports": len(records),
        "unique_by_class": counts,
        "references_by_class": by_references,
        "missing_libraries": missing,
        "missing_host_dependencies": [{"importer": entry["importer"], "chain": list(entry["chain"])} for entry in missing_hosts],
        "library_mismatch": sum(1 for record in records if record["library_mismatch"]),
        "symbol_mismatch": sum(1 for record in records if record["symbol_mismatch"]),
        "unsearched_providers": dict(sorted(unsearched.items())),
    }


def label(record):
    if record["name"] is None:
        text = record["nid"]
    else:
        mark = "" if record.get("name_verified", True) else " (name does not hash to this NID)"
        text = f"{record['nid']}  {record['name']}{mark}"
    if record.get("linux_lookup", record["nid"]) != record["nid"]:
        text += f" -> {record['linux_lookup']}"
    if record["weak"]:
        text += "  (weak import)"
    return f"{text}  (imported by {record['module']})" if record.get("module") else text


def locate_search_root(path):
    resolved = Path(os.path.realpath(path))
    if resolved.is_symlink():
        raise AuditError(f"{path}: registry path is a symbolic link loop")
    return resolved.parent


def locate_missing(names, roots, depth=4, *, fold=False):
    wanted_files = defaultdict(list)
    wanted_stems = defaultdict(list)
    for name in names:
        filename = origin_name(name)
        wanted_files[filename.lower() if fold else filename].append(name)
        if (stem := module_stem(filename, fold)) is not None:
            wanted_stems[stem].append(name)
    found = {}
    for root in roots:
        root = Path(root)
        if not root.is_dir():
            continue
        base = len(root.parts)
        for directory, directories, files in os.walk(root):
            if len(Path(directory).parts) - base >= depth:
                directories[:] = []
            for file in files:
                for filename in {file, file.removesuffix(".guest.prx")}:
                    exact = wanted_files.get(filename.lower() if fold else filename, ())
                    by_stem = wanted_stems.get(module_stem(filename, fold), ())
                    for name in (*exact, *by_stem):
                        found.setdefault(name, Path(directory))
    return found


def render(summary, records, missing, stops, missing_hosts=(), located=None):
    lines = [f"{summary['references']} references, {summary['unique_imports']} unique imports"]
    for kind in CLASSES:
        lines.append(f"  {kind:<12}{summary['unique_by_class'][kind]:>6} imports  {summary['references_by_class'][kind]:>6} references")
    if summary.get("unverified_macho_modules"):
        lines.extend(["", "Native Mach-O guest module imports and dependencies were not checked:"])
        lines.extend(f"  {name}" for name in summary["unverified_macho_modules"])
    for title, kind in (("Absent: no built library the loader searches exports these", "absent"), ("Stub: exported but throws when called", "stub"),
                        ("Partial: exported, throws only for inputs whose behaviour is unknown", "partial")):
        selected = [record for record in records if record["class"] == kind]
        if selected:
            lines.append("")
            lines.append(f"{title} ({len(selected)})")
            current = False
            for record in selected:
                if record["library"] != current:
                    current = record["library"]
                    lines.append(f"  [{current or 'library not named'}]")
                lines.append(f"    {label(record)}")
    mismatched = [record for record in records if record["symbol_mismatch"]]
    if mismatched:
        qualifier = "Qualified import" if all(record["library"] for record in mismatched) else "Import"
        lines.extend(["", f"{qualifier} names exported only as their NID ({len(mismatched)}): the loader cannot resolve these names"])
        lines.extend(f"  {label(record)} -> {nid_names.compute_nid(record['nid'])}" for record in mismatched)
    unsearched = sum(1 for record in records if record["unsearched_providers"])
    if unsearched:
        lines.extend(["", f"Absent imports with exports outside the Windows search scope ({unsearched})"])
        lines.extend(f"  {library}: {count} imports" for library, count in summary["unsearched_providers"].items())
    if stops:
        lines.append("")
        lines.append("Current stop (first unresolved import, in registry order)")
        for entry in stops:
            stop = entry["stop"]
            lines.append(f"  {entry['registry']}: none" if stop is None else f"  {entry['registry']}: {label(stop)} [{stop['library']}]")
    if missing:
        lines.append("")
        lines.append(f"Needed libraries with no file in --libs and no match in --modules ({len(missing)})")
        lines.extend(f"  {library}: {count} imports" for library, count in missing.items())
        if any(count == 0 for count in missing.values()):
            lines.append("  Libraries with 0 imports are declared dependencies; Windows can skip them if no import needs them")
        for library, directory in sorted((located or {}).items()):
            lines.append(f"  {library} is in {directory}: pass that directory with --modules")
    if missing_hosts:
        lines.append("")
        lines.append(f"Host dependencies with no file in --libs or --modules ({len(missing_hosts)})")
        lines.extend(f"  Importer: {entry['importer']} Chain: {' -> '.join(entry['chain'])}" for entry in missing_hosts)
    if summary["library_mismatch"]:
        lines.append("")
        lines.append(f"{summary['library_mismatch']} imports are exported only by a library other than the one they name: they resolve on Linux and can fail on Windows")
        mismatched = [record for record in records if record["library_mismatch"]]
        lines.extend(f"  {label(record)}: requested {record['library']}; observed providers: {', '.join(sorted(record['providers']))}"
                     for record in mismatched)
    return "\n".join(lines)


def main(argv=None, *, linux_output=None):
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="backslashreplace")
    if hasattr(sys.stderr, "reconfigure"):
        sys.stderr.reconfigure(encoding="utf-8", errors="backslashreplace")
    parser = argparse.ArgumentParser(description="classify the imports of a converted game against the built system libraries")
    parser.add_argument("registries", nargs="+", type=Path, help="JSON written by 'relinker --registry'")
    parser.add_argument("--libs", action="append", required=True, help="directory of built .prx files; repeat for several")
    parser.add_argument("--modules", action="append", default=[], help="directory of the title's own modules; each module's own imports are audited, from its registry when that is passed")
    parser.add_argument("--source", default=str(PRX), help="core/libs/prx tree used to find throwing stubs (default: this repository's)")
    parser.add_argument("--names", help="aerolib.csv style file (NID, name per line) used to name absent imports")
    parser.add_argument("--json", type=Path, help="write the full result to this file")
    parser.add_argument("--strict-stubs", action="store_true",
                        help="also fail when a referenced import resolves to a throwing stub")
    parser.add_argument("--strict-providers", action="store_true", help="fail when a named import is provided only by another library; retains the existing libc and title-module rules")
    parser.add_argument("--strict-partial", action="store_true", help="also fail when an import has known unsupported input paths")
    args = parser.parse_args(argv)
    try:
        dependency_registries = [needed_registry_path(path) for path in args.registries if path.name.endswith(".registry.json")]
        dependency_registries = [path for path in dependency_registries if path.exists()]
        if args.json:
            inputs = args.registries + dependency_registries + ([Path(args.names)] if args.names else [])
            inputs += [file for directory in args.libs for file in directory_files(directory, "*.prx")]
            inputs += [file for directory in args.modules for file in directory_files(directory, "*")]
            inputs += list(Path(args.source).rglob("*.cpp"))
            inputs += [file for file in Path(args.source).glob("*/CMakeLists.txt") if file.is_file()]
            output = Path(os.path.realpath(args.json))
            if any(output == Path(os.path.realpath(path)) or (args.json.exists() and args.json.samefile(path)) for path in inputs):
                raise AuditError(f"{args.json}: JSON output would overwrite an input file")
        registries = [(registry, read_registry(registry)) for registry in args.registries]
        dependencies = {path: read_needed_registry(path) for path in dependency_registries}
        needed = sorted({library for names in dependencies.values() for library in names})
        exports, libraries = built_libraries(args.libs)
        unverified_macho = set()
        macho_guest_exports = {}
        module_imports, module_exports, windows_exports, identities = read_modules(args.modules, unverified_macho=unverified_macho, macho_guest_exports=macho_guest_exports)
        for module in modules_with_registries(args.registries, module_imports):
            module_imports[module] = ([], module_imports[module][1])
        modules = set(module_imports)
        modules |= {name.removesuffix(".guest.prx") for name in modules if name.endswith(".guest.prx")}
        host_dependencies, windows, elf = built_host_dependencies(args.libs, available=libraries | modules)
        if unverified_macho and (windows or elf):
            raise AuditError("Mach-O guest modules cannot be audited with PE or ELF libraries: " + ", ".join(sorted(unverified_macho)))
        if windows_exports and (unverified_macho or libraries - windows - elf.keys()):
            raise AuditError("PE guest modules cannot be audited with Mach-O guest modules or libraries: " + ", ".join(sorted(windows_exports)))
        modules = ModuleNames(modules, fold=bool(windows), identities=identities)
        if elf.keys() == libraries and not windows_exports:
            registries = list(linux_registry_imports(registries, dependencies, elf, exports, modules, module_imports, linux_output))
        imports = [entry for _, entries in registries for entry in entries]
        stubs, partial = source_stub_classes(args.source)
        records, missing = audit(imports, exports, stubs, libraries, modules, module_imports, module_exports,
                                 needed_libraries=needed, windows_libraries=windows, windows_exports=windows_exports,
                                 macho_guest_exports=macho_guest_exports,
                                 partial=partial)
        missing_hosts = audit_host_dependencies(host_dependencies, libraries, modules, windows)
        if args.names:
            attach_names(records, load_names(args.names))
        summary = summarize(records, sum(record["references"] for record in records), missing, missing_hosts)
        summary["unverified_macho_modules"] = sorted(unverified_macho)
        stops = [{"registry": str(path), "stop": current_stop(entries, records)} for path, entries in registries]
        for record in records:
            record.pop("_linux_hosts", None)
        if args.json:
            commit, dirty = git_stamp(Path(args.source))
            json_stops = []
            for entry in stops:
                stop = entry["stop"] or {}
                row = {"registry": entry["registry"], "nid": stop.get("nid"), "library": stop.get("library"), "name": stop.get("name")}
                for key in ("linux_lookup", "guest_libc_fallback", "name_verified"):
                    if key in stop:
                        row[key] = stop[key]
                json_stops.append(row)
            result = {"source_commit": commit, "source_dirty": dirty, "registries": [str(path) for path in args.registries], "dependency_registries": [str(path) for path in dependency_registries], "needed_libraries": needed, **summary, "stops": json_stops, "imports": records}
            write_json(args.json, result)
        located = locate_missing(missing, {locate_search_root(path) for path in args.registries}, fold=modules.fold) if missing else None
    except AuditError as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 2
    except OSError as error:
        print(f"FAIL: {error.strerror}: {error.filename}" if error.filename else f"FAIL: {error}", file=sys.stderr)
        return 2
    print(render(summary, records, missing, stops, missing_hosts, located))
    return 1 if summary["unique_by_class"]["absent"] or summary["symbol_mismatch"] or missing or missing_hosts or (args.strict_providers and summary["library_mismatch"]) or (args.strict_stubs and summary["unique_by_class"]["stub"]) or (args.strict_partial and summary["unique_by_class"]["partial"]) else 0


if __name__ == "__main__":
    raise SystemExit(main())
