import contextlib
import io
import json
import os
import stat
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import import_audit
import nid_names

GLOBAL_FUNCTION = 0x12
LOCAL_FUNCTION = 0x02
STUB_SOURCE = "int APS5_VABI {name}(int value) {{ NotImplemented_nid_no_patch(__func__); return 0; }}\n"
DONE_SOURCE = "int APS5_VABI {name}(int value) {{ return value; }}\n"
MESSAGE_NID = "wTpfglkmv34"
MESSAGE_NAME = "sceMsgDialogProgressBarSetValue"
IMPORT_AUDIT_TEST_SHARDS = 3


def iter_test_cases(suite):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            yield from iter_test_cases(test)
        else:
            yield test


def discovered_test_cases():
    suite = unittest.defaultTestLoader.loadTestsFromModule(sys.modules[__name__])
    return list(iter_test_cases(suite))


def import_audit_test_shard(shard, shard_count=IMPORT_AUDIT_TEST_SHARDS):
    if shard_count <= 0 or shard < 0 or shard >= shard_count:
        raise ValueError("shard index must be within the shard count")
    return unittest.TestSuite(test for index, test in enumerate(discovered_test_cases()) if index % shard_count == shard)


class TestShardTests(unittest.TestCase):
    def test_shards_discover_each_case_once(self):
        discovered = [test.id() for test in discovered_test_cases()]
        shards = [[test.id() for test in import_audit_test_shard(shard)] for shard in range(IMPORT_AUDIT_TEST_SHARDS)]
        self.assertTrue(all(shards))
        self.assertEqual(sorted(name for shard in shards for name in shard), sorted(discovered))


def build_dual_metadata_elf(symbols, needed=(), gnu_hash=False, conflict=None):
    image = bytearray(build_sectionless_elf(symbols, needed, gnu_hash))
    dynamic = struct.unpack_from("<IIQQQQQQ", image, 120)
    tags = dict(struct.unpack_from("<qQ", image, position) for position in range(dynamic[2], dynamic[2] + dynamic[5], 16))
    symbol_offset, string_offset, dynamic_offset = tags[6] - 0x400000, tags[5] - 0x400000, dynamic[2]
    symbol_size = (len(symbols) + 1) * 24
    if conflict in ("symbols", "weakness"):
        replacement = bytearray(image[symbol_offset:symbol_offset + symbol_size])
        if conflict == "symbols":
            replacement[:] = bytes(symbol_size)
        else:
            replacement[24 + 4] = 0x22
        symbol_offset = len(image)
        image.extend(replacement)
    if conflict == "strings":
        replacement = bytes(image[string_offset:string_offset + tags[10]]).replace(b"alpha", b"other").replace(b"beta", b"else")
        string_offset = len(image)
        image.extend(replacement)
    if conflict == "needed":
        replacement = bytes(dynamic[5])
        dynamic_offset = len(image)
        image.extend(replacement)
    sections = len(image)
    image.extend(bytes(4 * 64))
    struct.pack_into("<Q", image, 40, sections)
    struct.pack_into("<HH", image, 58, 64, 4)
    struct.pack_into("<IIQQQQIIQQ", image, sections + 64, 0, 11, 2, tags[6], symbol_offset, symbol_size, 2, 1, 8, 24)
    struct.pack_into("<IIQQQQIIQQ", image, sections + 128, 0, 3, 2, tags[5], string_offset, tags[10], 0, 0, 1, 0)
    struct.pack_into("<IIQQQQIIQQ", image, sections + 192, 0, 6, 2, dynamic[3], dynamic_offset, dynamic[5], 2, 0, 8, 16)
    return image


def build_elf(symbols, needed=()):
    strings = b"\0"
    entries = [struct.pack("<IBBHQQ", 0, 0, 0, 0, 0, 0)]
    for name, index, info in symbols:
        entries.append(struct.pack("<IBBHQQ", len(strings), info, 0, index, 0, 0))
        strings += name.encode() + b"\0"
    libraries = []
    for library in needed:
        libraries.append(len(strings))
        strings += library.encode() + b"\0"
    table = b"".join(entries)
    table_offset = 64 + len(strings)
    table_offset += -table_offset % 8
    dynamic_offset = table_offset + len(table)
    dynamic_offset += -dynamic_offset % 8
    pairs = [(1, offset) for offset in libraries]
    if pairs:
        pairs.append((0, 0))
    dynamic = b"".join(struct.pack("<qQ", tag, value) for tag, value in pairs)
    sections_offset = dynamic_offset + len(dynamic)
    sections_offset += -sections_offset % 8
    image = bytearray(sections_offset + (4 if dynamic else 3) * 64)
    image[64:64 + len(strings)] = strings
    image[table_offset:table_offset + len(table)] = table
    if dynamic:
        image[dynamic_offset:dynamic_offset + len(dynamic)] = dynamic
        image[sections_offset + 192:sections_offset + 256] = struct.pack("<IIQQQQIIQQ", 0, 6, 2, 0, dynamic_offset, len(dynamic), 2, 0, 8, 16)
    image[sections_offset + 64:sections_offset + 128] = struct.pack("<IIQQQQIIQQ", 0, 11, 2, 0, table_offset, len(table), 2, 1, 8, 24)
    image[sections_offset + 128:sections_offset + 192] = struct.pack("<IIQQQQIIQQ", 0, 3, 2, 0, 64, len(strings), 0, 0, 1, 0)
    image[:64] = struct.pack("<16sHHIQQQIHHHHHH", b"\x7fELF\x02\x01\x01" + bytes(9), 3, 0x3e, 1, 0, 0, sections_offset, 0, 64, 0, 0, 64, 4 if dynamic else 3, 0)
    return bytes(image)


def build_sectionless_elf(symbols, needed=(), gnu_hash=False, gnu_buckets=(1,), extra_dynamic=(), extra_strings=()):
    strings = b"\0"
    entries = [struct.pack("<IBBHQQ", 0, 0, 0, 0, 0, 0)]
    for name, index, info in symbols:
        entries.append(struct.pack("<IBBHQQ", len(strings), info, 0, index, 0, 0))
        strings += name.encode() + b"\0"
    libraries = []
    for library in needed:
        libraries.append(len(strings))
        strings += library.encode() + b"\0"
    strings += b"".join(text.encode() + b"\0" for text in extra_strings)
    program_offset = 64
    content_offset = program_offset + 2 * 56
    strings_offset = content_offset
    symbols_offset = (strings_offset + len(strings) + 7) & ~7
    symbol_table = b"".join(entries)
    hash_offset = (symbols_offset + len(symbol_table) + 3) & ~3
    if gnu_hash:
        hash_table = struct.pack("<IIII", len(gnu_buckets), 1, 1, 0) + bytes(8)
        hash_table += b"".join(struct.pack("<I", index) for index in gnu_buckets)
        hash_table += b"".join(struct.pack("<I", 1 if index == len(entries) - 1 else 0) for index in range(1, len(entries)))
        hash_tag = 0x6ffffef5
    else:
        hash_table = struct.pack("<II", 1, len(entries)) + struct.pack("<I", 0) + bytes(4 * len(entries))
        hash_tag = 4
    dynamic_offset = (hash_offset + len(hash_table) + 7) & ~7
    dynamic = b"".join(struct.pack("<qQ", 1, value) for value in libraries)
    dynamic += b"".join(struct.pack("<qQ", tag, value) for tag, value in (
        (5, 0x400000 + strings_offset),
        (10, len(strings)),
        (6, 0x400000 + symbols_offset),
        (11, 24),
        (hash_tag, 0x400000 + hash_offset),
        *extra_dynamic,
        (0, 0),
    ))
    image = bytearray(dynamic_offset + len(dynamic))
    image[strings_offset:strings_offset + len(strings)] = strings
    image[symbols_offset:symbols_offset + len(symbol_table)] = symbol_table
    image[hash_offset:hash_offset + len(hash_table)] = hash_table
    image[dynamic_offset:dynamic_offset + len(dynamic)] = dynamic
    image[program_offset:program_offset + 56] = struct.pack("<IIQQQQQQ", 1, 7, 0, 0x400000, 0x400000, len(image), len(image), 0x1000)
    image[program_offset + 56:program_offset + 112] = struct.pack("<IIQQQQQQ", 2, 6, dynamic_offset, 0x400000 + dynamic_offset, 0x400000 + dynamic_offset, len(dynamic), len(dynamic), 8)
    image[:64] = struct.pack("<16sHHIQQQIHHHHHH", b"\x7fELF\x02\x01\x01" + bytes(9), 3, 0x3e, 1, 0, program_offset, 0, 0, 64, 56, 2, 64, 0, 0)
    return bytes(image)


def build_empty_gnu_imports(overrides=None, kinds=(6, 7), indices=(1, 2)):
    tags = {7: 0x401000, 8: 24, 9: 24, 23: 0x401018, 2: 24, 20: 7}
    tags.update(overrides or {})
    image = bytearray(build_sectionless_elf([("alpha", 0, GLOBAL_FUNCTION), ("beta", 0, 0x21)],
                                          ["libExample.prx"], gnu_hash=True, gnu_buckets=(0,),
                                          extra_dynamic=tuple((tag, value) for tag, value in tags.items() if value is not None)))
    image.extend(bytes(0x1030 - len(image)))
    for index, (kind, symbol_index) in enumerate(zip(kinds, indices)):
        struct.pack_into("<QQq", image, 0x1000 + index * 24, 0x402000 + index * 8, symbol_index << 32 | kind, 0)
    struct.pack_into("<QQ", image, 64 + 32, len(image), len(image))
    return image


def build_sce_module(symbols, needed=(), extra_dynamic=(), table_tags=None, block_types=(0x61000000,), extra_strings=()):
    strings = b"\0"
    entries = [struct.pack("<IBBHQQ", 0, 0, 0, 0, 0, 0)]
    for name, index, info in symbols:
        entries.append(struct.pack("<IBBHQQ", len(strings), info, 0, index, 0, 0))
        strings += name.encode() + b"\0"
    libraries = []
    for library in needed:
        libraries.append(len(strings))
        strings += library.encode() + b"\0"
    strings += b"".join(text.encode() + b"\0" for text in extra_strings)
    symbol_table = b"".join(entries)
    program_offset = 64
    count = 2 + len(block_types)
    block_offset = program_offset + count * 56
    strings_in_block = 0x18
    symbols_in_block = (strings_in_block + len(strings) + 7) & ~7
    dynamic_in_block = (symbols_in_block + len(symbol_table) + 7) & ~7
    if table_tags is None:
        table_tags = ((0x61000035, strings_in_block), (0x61000037, len(strings)), (0x61000039, symbols_in_block), (0x6100003b, 24), (0x6100003f, len(symbol_table)))
    dynamic = b"".join(struct.pack("<qQ", 1, value) for value in libraries)
    dynamic += b"".join(struct.pack("<qQ", tag, value) for tag, value in (*table_tags, *extra_dynamic, (0, 0)))
    block = bytearray(dynamic_in_block + len(dynamic))
    block[strings_in_block:strings_in_block + len(strings)] = strings
    block[symbols_in_block:symbols_in_block + len(symbol_table)] = symbol_table
    block[dynamic_in_block:] = dynamic
    dynamic_offset = block_offset + dynamic_in_block
    image = bytearray(block_offset + len(block))
    image[block_offset:] = block
    headers = [struct.pack("<IIQQQQQQ", 1, 5, 0, 0x400000, 0x400000, block_offset, block_offset, 0x1000),
               struct.pack("<IIQQQQQQ", 2, 6, dynamic_offset, 0, 0, len(dynamic), len(dynamic), 8)]
    headers += [struct.pack("<IIQQQQQQ", kind, 4, block_offset, 0, 0, len(block), len(block), 16) for kind in block_types]
    image[program_offset:block_offset] = b"".join(headers)
    image[:64] = struct.pack("<16sHHIQQQIHHHHHH", b"\x7fELF\x02\x01\x01" + bytes(9), 0xfe18, 0x3e, 1, 0, program_offset, 0, 0, 64, 56, count, 64, 0, 0)
    return bytes(image)


def build_identified_module(symbols, needed=(), soname=None, declared=(), build=build_sectionless_elf, tag=0x61000043):
    offset = 1 + sum(len(name.encode()) + 1 for name in (*(symbol[0] for symbol in symbols), *needed))
    tags, strings = [], []
    for position, name in enumerate(declared):
        tags.append((tag, position << 48 | 0x0101 << 32 | offset))
        strings.append(name)
        offset += len(name.encode()) + 1
    if soname is not None:
        tags.append((14, offset))
        strings.append(soname)
    return build(symbols, needed, extra_dynamic=tuple(tags), extra_strings=tuple(strings))


def gnu_hash_chain_offset(image):
    header = struct.unpack_from("<16sHHIQQQIHHHHHH", image)
    segments = [struct.unpack_from("<IIQQQQQQ", image, header[5] + index * header[9])
                for index in range(header[10])]
    dynamic = next(segment for segment in segments if segment[0] == 2)
    tags = dict(struct.unpack_from("<qQ", image, position)
                for position in range(dynamic[2], dynamic[2] + dynamic[5], 16))
    address = tags[0x6ffffef5]
    load = next(segment for segment in segments
                if segment[0] == 1 and segment[3] <= address < segment[3] + segment[5])
    hash_offset = address - load[3] + load[2]
    bucket_count, _, bloom_count, _ = struct.unpack_from("<IIII", image, hash_offset)
    return hash_offset + struct.calcsize("<IIII") + bloom_count * struct.calcsize("<Q") + bucket_count * struct.calcsize("<I")


def exporting(*names):
    return build_elf([(name, 1, GLOBAL_FUNCTION) for name in names])


def elf_dynamic_range_fields(image):
    sections = struct.unpack_from("<Q", image, 40)[0]
    if sections:
        return sections + 192 + 24, sections + 192 + 32
    return 120 + 8, 120 + 32


def with_elf_symbol_table_range(image, offset, size):
    image = bytearray(image)
    section_offset = struct.unpack_from("<Q", image, 40)[0] + 64
    struct.pack_into("<QQ", image, section_offset + 24, offset, size)
    return bytes(image)


def uleb(value):
    out = b""
    while True:
        byte, value = value & 0x7f, value >> 7
        out += bytes([byte | (0x80 if value else 0)])
        if not value:
            return out


def build_macho(names, needed=(), trie_command=0x80000033):
    leaves = [b"\x02\x00" + uleb(0x1000 + 16 * index) for index in range(len(names))]
    leaves = [bytes([len(leaf) - 1]) + leaf[1:] + b"\0" for leaf in leaves]
    labels = [b"_" + name.encode() + b"\0" for name in names]
    root_size = 2 + sum(len(label) + 2 for label in labels)
    offsets, cursor = [], root_size
    for leaf in leaves:
        offsets.append(cursor)
        cursor += len(leaf)
    trie = b"\0" + bytes([len(names)]) + b"".join(label + bytes([offset & 0x7f | 0x80, offset >> 7]) for label, offset in zip(labels, offsets)) + b"".join(leaves)
    commands = []
    for library in needed:
        name = library.encode() + b"\0"
        size = (24 + len(name) + 7) // 8 * 8
        commands.append(struct.pack("<IIIIII", 0xc, size, 24, 2, 0, 0) + name.ljust(size - 24, b"\0"))
    trie_size = 16 if trie_command == 0x80000033 else 48
    size = sum(len(command) for command in commands) + trie_size
    data = 32 + size
    if trie_size == 48:
        commands.append(struct.pack("<12I", trie_command, 48, 0, 0, 0, 0, 0, 0, 0, 0, data, len(trie)))
    else:
        commands.append(struct.pack("<IIII", trie_command, 16, data, len(trie)))
    header = struct.pack("<IiiIIIII", 0xfeedfacf, 0x01000007, 3, 6, len(commands), size, 0, 0)
    return header + b"".join(commands) + trie


def build_pe(names):
    section_rva, raw_offset = 0x1000, 0x200
    strings, rvas = b"", []
    start = 40 + 10 * len(names)
    for name in names:
        rvas.append(section_rva + start + len(strings))
        strings += name.encode() + b"\0"
    raw = struct.pack("<IIHHIIIIIII", 0, 0, 0, 0, 0, 1, len(names), len(names), section_rva + 40, section_rva + 40 + 4 * len(names), section_rva + 40 + 8 * len(names))
    raw += b"".join(struct.pack("<I", 0x2000 + 16 * index) for index in range(len(names)))
    raw += b"".join(struct.pack("<I", rva) for rva in rvas)
    raw += b"".join(struct.pack("<H", index) for index in range(len(names))) + strings
    image = bytearray(raw_offset)
    image[0:2] = b"MZ"
    image[0x3c:0x40] = struct.pack("<I", 0x40)
    image[0x40:0x44] = b"PE\0\0"
    image[0x44:0x58] = struct.pack("<HHIIIHH", 0x8664, 2, 0, 0, 0, 240, 0x2022)
    image[0x58:0x5a] = struct.pack("<H", 0x20b)
    image[0x58 + 60:0x58 + 64] = struct.pack("<I", raw_offset)
    image[0x58 + 108:0x58 + 112] = struct.pack("<I", 16)
    image[0x58 + 112:0x58 + 120] = struct.pack("<II", section_rva, len(raw))
    image[0x58 + 240:0x58 + 280] = struct.pack("<8sIIIIIIHHI", b".edata", len(raw), section_rva, len(raw), raw_offset, 0, 0, 0, 0, 0x40000040)
    image[0x58 + 280:0x58 + 320] = struct.pack("<8sIIIIIIHHI", b".text", 16 * max(1, len(names)), 0x2000, 16 * max(1, len(names)), raw_offset + len(raw), 0, 0, 0, 0, 0x60000020)
    return bytes(image) + raw + b"\xc3" * (16 * max(1, len(names)))


def with_pe_alias_section(image, address, size=16, raw_size=16, first=False):
    image = bytearray(image)
    count = struct.unpack_from("<H", image, 0x40 + 6)[0]
    table = 0x58 + struct.unpack_from("<H", image, 0x40 + 20)[0]
    offset = len(image)
    image.extend(bytes(raw_size))
    entry = struct.pack("<8sIIIIIIHHI", b".alias", size, address, raw_size, offset, 0, 0, 0, 0, 0x40000040)
    entries = bytes(image[table:table + count * 40])
    image[table:table + (count + 1) * 40] = entry + entries if first else entries + entry
    struct.pack_into("<H", image, 0x40 + 6, count + 1)
    return image


def with_pe_optional_header(image, magic, size, count):
    image = bytearray(image)
    optional = 0x58
    directory = 96 if magic == 0x10b else 112
    exports = bytes(image[optional + 112:optional + 120])
    sections = bytes(image[optional + 240:optional + 320])
    image[optional + 96:optional + 320] = bytes(224)
    struct.pack_into("<H", image, 0x40 + 20, size)
    struct.pack_into("<H", image, optional, magic)
    struct.pack_into("<I", image, optional + directory - 4, count)
    image[optional + directory:optional + directory + 8] = exports
    image[optional + size:optional + size + 80] = sections
    return bytes(image)


def build_pe_with_imports(dlls, names=()):
    idata_rva, edata_rva, text_rva, raw_offset = 0x1000, 0x2000, 0x3000, 0x200
    directory, strings = b"", b""
    for dll in dlls:
        directory += struct.pack("<IIIII", 0, 0, 0, idata_rva + 20 * (len(dlls) + 1) + len(strings), 0)
        strings += dll.encode() + b"\0"
    idata = directory + bytes(20) + strings
    exported, rvas = b"", []
    start = 40 + 10 * len(names)
    for name in names:
        rvas.append(edata_rva + start + len(exported))
        exported += name.encode() + b"\0"
    edata = struct.pack("<IIHHIIIIIII", 0, 0, 0, 0, 0, 1, len(names), len(names), edata_rva + 40, edata_rva + 40 + 4 * len(names), edata_rva + 40 + 8 * len(names))
    edata += b"".join(struct.pack("<I", text_rva + 16 * index) for index in range(len(names)))
    edata += b"".join(struct.pack("<I", rva) for rva in rvas)
    edata += b"".join(struct.pack("<H", index) for index in range(len(names))) + exported
    text = b"\xc3" * (16 * max(1, len(names)))
    image = bytearray(raw_offset)
    image[0:2] = b"MZ"
    image[0x3c:0x40] = struct.pack("<I", 0x40)
    image[0x40:0x44] = b"PE\0\0"
    image[0x44:0x58] = struct.pack("<HHIIIHH", 0x8664, 3, 0, 0, 0, 240, 0x2022)
    image[0x58:0x5a] = struct.pack("<H", 0x20b)
    image[0x58 + 60:0x58 + 64] = struct.pack("<I", raw_offset)
    image[0x58 + 108:0x58 + 112] = struct.pack("<I", 16)
    image[0x58 + 112:0x58 + 120] = struct.pack("<II", edata_rva, len(edata))
    image[0x58 + 120:0x58 + 128] = struct.pack("<II", idata_rva, len(directory) + 20)
    image[0x58 + 240:0x58 + 280] = struct.pack("<8sIIIIIIHHI", b".idata", len(idata), idata_rva, len(idata), raw_offset, 0, 0, 0, 0, 0x40000040)
    image[0x58 + 280:0x58 + 320] = struct.pack("<8sIIIIIIHHI", b".edata", len(edata), edata_rva, len(edata), raw_offset + len(idata), 0, 0, 0, 0, 0x40000040)
    image[0x58 + 320:0x58 + 360] = struct.pack("<8sIIIIIIHHI", b".text", len(text), text_rva, len(text), raw_offset + len(idata) + len(edata), 0, 0, 0, 0, 0x60000020)
    return bytes(image) + idata + edata + text


def write_source(root, library, text):
    directory = Path(root) / library
    directory.mkdir(parents=True, exist_ok=True)
    (directory / "Export.cpp").write_text(text, encoding="utf-8")


def write_registry(path, entries, encoding="utf-8"):
    records = []
    for entry in entries:
        record = {"nid": entry[0], "library": entry[1], "relocationType": "R_X86_64_GLOB_DAT"}
        if len(entry) > 2:
            record["weak"] = entry[2]
        records.append(record)
    path.write_text(json.dumps(records), encoding=encoding)


class Workspace:
    def __init__(self):
        self._directory = tempfile.TemporaryDirectory()
        self.root = Path(self._directory.name)
        self.libs = self.root / "libs"
        self.modules = self.root / "modules"
        self.source = self.root / "prx"
        for path in (self.libs, self.modules, self.source):
            path.mkdir()

    def close(self):
        self._directory.cleanup()

    def run(self, registry, *extra, registries=()):
        out, err = io.StringIO(), io.StringIO()
        arguments = [str(registry), *map(str, registries), "--libs", str(self.libs), "--modules", str(self.modules), "--source", str(self.source), *extra]
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = import_audit.main(arguments)
        return code, out.getvalue(), err.getvalue()


class ImportAuditTests(unittest.TestCase):
    def test_cli_error_paths_are_utf8_under_an_ascii_environment(self):
        registry = self.work.root / "\u65e5\u672c\u8a9e.json"
        result = subprocess.run(
            [sys.executable, str(Path(import_audit.__file__)), str(registry),
             "--libs", str(self.work.libs), "--source", str(self.work.source)],
            env=dict(os.environ, PYTHONIOENCODING="ascii"), capture_output=True, timeout=20)
        self.assertEqual(result.returncode, 2)
        self.assertIn(str(registry), result.stderr.decode("utf-8"))
        self.assertNotIn(b"Traceback", result.stderr)
        self.assertEqual(result.stdout, b"")


    def test_deeply_nested_registries_are_audit_errors(self):
        registry = self.work.root / "game.registry.json"
        registry.write_text("[" * 200000, encoding="utf-8")
        code, out, err = self.work.run(registry)
        self.assertEqual(code, 2, err)
        self.assertIn("cannot read registry", err)
        registry.write_text("[]", encoding="utf-8")
        registry.with_name("game.needed.json").write_text("[" * 200000, encoding="utf-8")
        code, out, err = self.work.run(registry)
        self.assertEqual(code, 2, err)
        self.assertIn("cannot read needed libraries", err)

    def test_windows_guest_dependencies_use_host_prx_suffixes(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_pe(["AAAAAAAAAAA"]))
        (work.modules / "guest.so").write_bytes(build_elf([], ["libSceA.sprx"]))
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        for suffix in (".sprx", ".suprx", ".debug_prx"):
            with self.subTest(suffix=suffix):
                name = "libSceA" + suffix
                write_registry(registry, [("AAAAAAAAAAA", name)])
                registry.with_name("game.needed.json").write_text(json.dumps([name]))
                code, out, err = work.run(registry, "--strict-providers", "--json", str(result))
                self.assertEqual((code, err), (0, ""))
                data = json.loads(result.read_text())
                self.assertEqual(data["missing_libraries"], {})
                self.assertEqual(data["library_mismatch"], 0)
                self.assertEqual(data["imports"][0]["providers"], ["libSceA.prx"])

    def test_windows_suffix_lookup_matches_provider_case_insensitively(self):
        work = self.work
        (work.libs / "LibSceA.prx").write_bytes(build_pe(["AAAAAAAAAAA"]))
        (work.modules / "guest.so").write_bytes(build_elf([], ["libscea.sprx"]))
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [("AAAAAAAAAAA", "libscea.sprx")])
        registry.with_name("game.needed.json").write_text(json.dumps(["libscea.sprx"]))
        code, _, err = work.run(registry, "--strict-providers", "--json", str(result))
        self.assertEqual((code, err), (0, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["missing_libraries"], {})
        self.assertEqual(data["library_mismatch"], 0)
        self.assertEqual(data["imports"][0]["providers"], ["LibSceA.prx"])

    def test_windows_prx_suffix_lookup_folds_the_suffix_case(self):
        work = self.work
        (work.libs / "LibSceA.prx").write_bytes(build_pe(["AAAAAAAAAAA"]))
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        for suffix, expected_missing in (
                (".sprx", False), (".SPRX", True), (".suprx", False), (".SUPRX", True),
                (".debug_prx", False), (".DEBUG_PRX", True), (".prx", False), (".PRX", False)):
            with self.subTest(suffix=suffix):
                name = "libscea" + suffix
                (work.modules / "guest.so").write_bytes(build_elf([], [name]))
                write_registry(registry, [("AAAAAAAAAAA", name)])
                registry.with_name("game.needed.json").write_text(json.dumps([name]))
                code, _, err = work.run(registry, "--strict-providers", "--json", str(result))
                self.assertEqual((code, err), (1 if expected_missing else 0, ""))
                data = json.loads(result.read_text())
                self.assertEqual(data["missing_libraries"], {name: 1} if expected_missing else {})
                self.assertEqual(data["library_mismatch"], int(expected_missing))
                self.assertEqual(data["imports"][0]["providers"], ["LibSceA.prx"])

    def test_elf_guest_dependencies_use_host_prx_suffixes(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        for suffix in (".sprx", ".suprx", ".debug_prx"):
            with self.subTest(suffix=suffix):
                name = "libSceA" + suffix
                write_registry(registry, [("AAAAAAAAAAA", name)])
                registry.with_name("game.needed.json").write_text(json.dumps([name]))
                code, _, err = work.run(registry, "--strict-providers", "--json", str(result))
                self.assertEqual((code, err), (0, ""))
                data = json.loads(result.read_text())
                self.assertEqual(data["missing_libraries"], {})
                self.assertEqual(data["library_mismatch"], 0)
                self.assertEqual(data["imports"][0]["providers"], ["libSceA.prx"])

    def test_gnm_padebug_dependency_uses_libscegnmdriver(self):
        work = self.work
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        for kind, provider in (("pe", build_pe(["AAAAAAAAAAA"])), ("elf", exporting("AAAAAAAAAAA"))):
            (work.libs / "libSceGnmDriver.prx").write_bytes(provider)
            for name in ("libSceGnmDriver_padebug.prx", "libSceGnmDriver_padebug.sprx"):
                with self.subTest(kind=kind, name=name):
                    write_registry(registry, [("AAAAAAAAAAA", name)])
                    registry.with_name("game.needed.json").write_text(json.dumps([name]))
                    code, _, err = work.run(registry, "--strict-providers", "--json", str(result))
                    self.assertEqual((code, err), (0, ""))
                    data = json.loads(result.read_text())
                    self.assertEqual(data["missing_libraries"], {})
                    self.assertEqual(data["library_mismatch"], 0)
                    self.assertEqual(data["imports"][0]["providers"], ["libSceGnmDriver.prx"])

    def test_ssl2_dependency_uses_libscessl(self):
        work = self.work
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        for kind, provider in (("pe", build_pe(["AAAAAAAAAAA"])), ("elf", exporting("AAAAAAAAAAA"))):
            (work.libs / "libSceSsl.prx").write_bytes(provider)
            for name in ("libSceSsl2.prx", "libSceSsl2.sprx"):
                with self.subTest(kind=kind, name=name):
                    write_registry(registry, [("AAAAAAAAAAA", name)])
                    registry.with_name("game.needed.json").write_text(json.dumps([name]))
                    code, _, err = work.run(registry, "--strict-providers", "--json", str(result))
                    self.assertEqual((code, err), (0, ""))
                    data = json.loads(result.read_text())
                    self.assertEqual(data["missing_libraries"], {})
                    self.assertEqual(data["library_mismatch"], 0)
                    self.assertEqual(data["imports"][0]["providers"], ["libSceSsl.prx"])

    def test_usbd_sdk_dependency_uses_libsceusbd(self):
        work = self.work
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        for kind, provider in (("pe", build_pe(["AAAAAAAAAAA"])), ("elf", exporting("AAAAAAAAAAA"))):
            (work.libs / "libSceUsbd.prx").write_bytes(provider)
            for library in ("libSceUsbd.so", ""):
                with self.subTest(kind=kind, library=library):
                    write_registry(registry, [("AAAAAAAAAAA", library)])
                    registry.with_name("game.needed.json").write_text(json.dumps(["libSceUsbd.so"]))
                    code, _, err = work.run(registry, "--strict-providers", "--json", str(result))
                    self.assertEqual((code, err), (0, ""))
                    data = json.loads(result.read_text())
                    self.assertEqual(data["missing_libraries"], {})
                    self.assertEqual(data["library_mismatch"], 0)
                    self.assertEqual(data["imports"][0]["providers"], ["libSceUsbd.prx"])

    def test_elf_suffix_lookup_keeps_the_suffix_case_and_missing_libraries(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        for name in ("libSceA.SPRX", "libscea.sprx", "libMissing.sprx"):
            with self.subTest(name=name):
                write_registry(registry, [("AAAAAAAAAAA", name)])
                registry.with_name("game.needed.json").write_text(json.dumps([name]))
                code, _, err = work.run(registry, "--json", str(result))
                self.assertEqual((code, err), (1, ""))
                data = json.loads(result.read_text())
                self.assertEqual(data["missing_libraries"], {name: 1})

    def test_windows_suffix_lookup_preserves_guest_and_missing_libraries(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_pe(["AAAAAAAAAAA"]))
        (work.modules / "libSceA.sprx").write_bytes(exporting("BBBBBBBBBBB"))
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [("BBBBBBBBBBB", "libSceA.sprx")])
        registry.with_name("game.needed.json").write_text(json.dumps(["libSceA.sprx", "libMissing.sprx"]))
        code, _, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["missing_libraries"], {"libMissing.sprx": 0})
        self.assertEqual(data["imports"][0]["class"], "module")
        self.assertEqual(data["library_mismatch"], 0)

    def test_registry_weak_flags_are_booleans(self):
        registry = self.work.root / "game.json"
        output = self.work.root / "audit.json"
        output.write_bytes(b"previous report")
        for weak in ("false", "true", 0, 1, None, [], {}):
            with self.subTest(weak=weak):
                registry.write_text(json.dumps([{"nid": "AAAAAAAAAAA", "library": "libSceA.prx", "weak": weak}]), encoding="utf-8")
                with self.assertRaisesRegex(import_audit.AuditError, "boolean 'weak'"):
                    import_audit.read_registry(registry)
                code, out, err = self.work.run(registry, "--json", str(output))
                self.assertEqual((code, out), (2, ""))
                self.assertIn("boolean 'weak'", err)
                self.assertEqual(output.read_bytes(), b"previous report")
        for fields, expected in (({}, False), ({"weak": False}, False), ({"weak": True}, True)):
            registry.write_text(json.dumps([dict(nid="AAAAAAAAAAA", library="libSceA.prx", **fields)]), encoding="utf-8")
            self.assertEqual(import_audit.read_registry(registry), [("AAAAAAAAAAA", "libSceA.prx", expected)])

    def test_test_file_aliases_cannot_override_production_stubs(self):
        source = self.work.source
        text = 'APS5_EXPORT("AAAAAAAAAAA", sceExample);\n' + STUB_SOURCE.format(name="sceExample")
        write_source(source, "libSceExample", text)
        test = source / "libSceExample" / "tests" / "Alias.cpp"
        test.parent.mkdir()
        test.write_text('APS5_EXPORT("BBBBBBBBBBB", sceExample);\n', encoding="utf-8")
        stubs = import_audit.source_stubs(source)
        self.assertEqual(stubs, {("libSceExample.prx", "AAAAAAAAAAA"): "sceExample"})
        records, _ = import_audit.audit([("AAAAAAAAAAA", "libSceExample.prx", False)],
                                       {"AAAAAAAAAAA": ["libSceExample.prx"]}, stubs,
                                       {"libSceExample.prx"}, set())
        self.assertEqual(records[0]["class"], "stub")


    def setUp(self):
        self.work = Workspace()
        self.addCleanup(self.work.close)

    def test_named_imports_use_literal_exports_and_keep_unresolved_names(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting("strcmp", "_Z3foov", "AAAAAAAAAAA"))
        registry, report = work.root / "homebrew.registry.json", work.root / "audit.json"
        write_registry(registry, [("strcmp", ""), ("strcmp", ""), ("_Z3foov", "libc.prx"),
                                  ("AAAAAAAAAAA#A#B", "libc.prx"), ("missing_function", "", True)])
        code, _, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(report.read_text(encoding="utf-8"))
        records = {record["nid"]: record for record in data["imports"]}
        self.assertEqual(data["references"], 5)
        self.assertEqual(data["unique_by_class"], {"implemented": 3, "partial": 0, "stub": 0, "absent": 1, "module": 0})
        self.assertEqual(records["strcmp"]["references"], 2)
        self.assertEqual(records["strcmp"]["providers"], ["libc.prx"])
        self.assertTrue(records["missing_function"]["weak"])
        self.assertIsNone(data["stops"][0]["nid"])

    def test_linux_lookup_uses_only_the_emitted_name_per_registry(self):
        work = self.work
        name, nid = "strlen", nid_names.compute_nid("strlen")
        literal, hashed = work.root / "literal.registry.json", work.root / "hashed.registry.json"
        report = work.root / "audit.json"
        for path, lookup in ((literal, name), (hashed, nid)):
            path.write_text(json.dumps([{"nid": name, "library": "", "linuxLookup": lookup}] * 2))
        for export, missing in ((name, nid), (nid, name)):
            (work.libs / "host.prx").write_bytes(exporting(export))
            for first, second in ((literal, hashed), (hashed, literal)):
                with self.subTest(export=export, first=first):
                    code, out, err = work.run(first, "--json", str(report), registries=[second])
                    self.assertEqual((code, err), (1, ""))
                    data = json.loads(report.read_text())
                    self.assertEqual((data["references"], data["unique_imports"]), (4, 2))
                    records = {row["linux_lookup"]: row for row in data["imports"]}
                    self.assertEqual(records[missing]["class"], "absent")
                    self.assertEqual(records[export]["providers"], ["host.prx"])
                    unresolved = literal if missing == name else hashed
                    self.assertEqual([stop["nid"] for stop in data["stops"]],
                                     [name if path == unresolved else None for path in (first, second)])
                    self.assertIn(missing, out)

        (work.libs / "host.prx").write_bytes(exporting("other"))
        code, _, err = work.run(literal, "--json", str(report), registries=[hashed])
        self.assertEqual((code, err), (1, ""))
        stops = json.loads(report.read_text())["stops"]
        self.assertEqual([(stop["registry"], stop["nid"], stop["linux_lookup"]) for stop in stops],
                         [(str(literal), name, name), (str(hashed), name, nid)])

    def test_linux_lookup_lists_all_built_providers(self):
        work = self.work
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        registry.write_text(json.dumps([{"nid": "shared", "library": "", "linuxLookup": "shared"}]))
        import_audit.needed_registry_path(registry).write_text(json.dumps(["host.prx"]))
        providers = ["a.prx", "b.prx"]
        for name in providers:
            (work.libs / name).write_bytes(exporting("shared"))
        host = work.libs / "host.prx"
        for needed in (providers, providers[::-1], []):
            with self.subTest(needed=needed):
                host.write_bytes(build_elf([], needed))
                code, _, err = work.run(registry, "--json", str(report))
                self.assertEqual((code, err), (0, ""))
                data = json.loads(report.read_text())
                self.assertEqual(data["needed_libraries"], ["host.prx"])
                self.assertCountEqual(data["imports"][0]["providers"], providers)
                self.assertIsNone(data["stops"][0]["nid"])

        host.write_bytes(build_elf([], providers))
        (work.libs / "b.prx").unlink()
        code, _, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(report.read_text())
        self.assertEqual(data["imports"][0]["providers"], ["a.prx"])
        self.assertIsNone(data["stops"][0]["nid"])
        self.assertEqual(data["missing_host_dependencies"], [
            {"importer": "host.prx", "chain": ["host.prx", "b.prx"]},
        ])

    def test_linux_lookup_preserves_weak_and_legacy_imports(self):
        name, nid = "strlen", nid_names.compute_nid("strlen")
        registry, report = self.work.root / "app.registry.json", self.work.root / "audit.json"
        registry.write_text(json.dumps([{"nid": name, "library": "", "linuxLookup": name, "weak": True},
                                        {"nid": name, "library": ""}]))
        (self.work.libs / "host.prx").write_bytes(exporting(nid))
        code, _, err = self.work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(report.read_text())
        self.assertIsNone(data["stops"][0]["nid"])
        self.assertEqual(data["unique_by_class"]["absent"], 1)
        self.assertEqual(data["unique_by_class"]["implemented"], 1)

    def test_linux_lookup_ignores_guest_qualified_exports(self):
        name, nid = "strlen", nid_names.compute_nid("strlen")
        (self.work.libs / "host.prx").write_bytes(exporting("unused"))
        (self.work.modules / "side.prx.guest.prx").write_bytes(exporting(nid + "#guest"))
        registry = self.work.root / "game.registry.json"
        registry.write_text(json.dumps([{"nid": name, "library": "", "linuxLookup": nid}]))
        self.assertEqual(self.work.run(registry)[0], 1)

    def test_invalid_linux_lookup_is_rejected(self):
        registry = self.work.root / "app.registry.json"
        for symbol, library, lookup in (("foo", "", None), ("foo", "", 0), ("foo", "", "bar"),
                                        ("foo", "a.prx", "foo"), ("foo#A#B", "", "foo")):
            with self.subTest(symbol=symbol, library=library, lookup=lookup):
                registry.write_text(json.dumps([{"nid": symbol, "library": library, "linuxLookup": lookup}]))
                with self.assertRaisesRegex(import_audit.AuditError, "linuxLookup"):
                    import_audit.read_registry(registry)

    def test_named_imports_fall_back_to_nid_exports(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting("j4ViWNHEgww"))
        registry, report = work.root / "homebrew.registry.json", work.root / "audit.json"
        write_registry(registry, [("strlen", ""), ("strlen", ""),
                                  ("missing_function", "", True)])
        code, _, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(report.read_text(encoding="utf-8"))
        records = {record["nid"]: record for record in data["imports"]}
        self.assertEqual(data["references"], 3)
        self.assertEqual(records["strlen"]["references"], 2)
        self.assertEqual(records["strlen"]["class"], "implemented")
        self.assertEqual(records["strlen"]["providers"], ["libc.prx"])
        self.assertEqual(records["missing_function"]["class"], "absent")
        self.assertTrue(records["missing_function"]["weak"])
        self.assertIsNone(data["stops"][0]["nid"])

    def test_nid_only_exports_do_not_resolve_literal_import_names(self):
        work = self.work
        name, nid = "strlen", nid_names.compute_nid("strlen")
        registry, report = work.root / "sdk.registry.json", work.root / "audit.json"
        for image in (exporting(nid), build_pe([nid])):
            (work.libs / "libc.prx").write_bytes(image)
            for stub in (False, True):
                write_source(work.source, "libc", (STUB_SOURCE if stub else DONE_SOURCE).format(name=name))
                for weak in (False, True):
                    with self.subTest(pe=image.startswith(b"MZ"), stub=stub, weak=weak):
                        write_registry(registry, [(name, "libc.prx", weak)])
                        code, out, err = work.run(registry, "--json", str(report))
                        self.assertEqual((code, err), (1, ""))
                        data = json.loads(report.read_text(encoding="utf-8"))
                        record, = data["imports"]
                        self.assertEqual(record["class"], "stub" if stub else "implemented")
                        self.assertEqual(record["providers"], ["libc.prx"])
                        self.assertTrue(record["symbol_mismatch"])
                        self.assertEqual(data["symbol_mismatch"], 1)
                        self.assertEqual(data["stops"][0]["nid"], None if weak else name)
                        self.assertIn("Qualified import names exported only as their NID", out)
                        self.assertIn(f"-> {nid}", out)

    def test_name_mismatch_requires_a_resolved_host_fallback(self):
        name, library = "strlen", "libc.prx"
        exports = {nid_names.compute_nid(name): [library]}
        for providers, modules, kind, mismatch in (({}, set(), "absent", False),
                                                   (exports, {library}, "module", False),
                                                   (exports, set(), "implemented", True)):
            with self.subTest(kind=kind):
                records, _ = import_audit.audit([(name, library, False)], providers, {}, {library}, modules,
                                               module_exports=exports if modules else {})
                self.assertEqual(records[0]["class"], kind)
                self.assertEqual(records[0]["symbol_mismatch"], mismatch)

    def test_literal_exports_resolve_without_a_name_mismatch(self):
        work = self.work
        name, nid = "strlen", nid_names.compute_nid("strlen")
        registry, report = work.root / "sdk.registry.json", work.root / "audit.json"
        for image in (exporting(name, nid), build_pe(sorted([name, nid]))):
            with self.subTest(pe=image.startswith(b"MZ")):
                (work.libs / "libc.prx").write_bytes(image)
                write_registry(registry, [(name, "libc.prx"), (nid, "libc.prx")])
                code, out, err = work.run(registry, "--json", str(report))
                self.assertEqual((code, err), (0, ""))
                data = json.loads(report.read_text(encoding="utf-8"))
                self.assertEqual(data["symbol_mismatch"], 0)
                self.assertTrue(all(not record["symbol_mismatch"] for record in data["imports"]))
                self.assertIsNone(data["stops"][0]["nid"])
                self.assertNotIn("Qualified import names exported only as their NID", out)

    def test_unscoped_windows_imports_keep_the_loaders_nid_fallback(self):
        work = self.work
        name, nid = "strlen", nid_names.compute_nid("strlen")
        registry, report = work.root / "sdk.registry.json", work.root / "audit.json"
        write_registry(registry, [(name, "")])
        (work.libs / "libc.prx").write_bytes(build_pe([nid]))
        code, out, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (0, ""))
        data = json.loads(report.read_text(encoding="utf-8"))
        self.assertEqual(data["symbol_mismatch"], 0)
        self.assertIsNone(data["stops"][0]["nid"])

    def test_converted_macos_guest_modules_provide_their_exports(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_macho(["AAAAAAAAAAA"]))
        (work.modules / "original.prx").write_bytes(build_elf([("DDDDDDDDDDD", 1, GLOBAL_FUNCTION)]))
        (work.modules / "libSceFios2.prx.guest.prx").write_bytes(build_macho(["CCCCCCCCCCC"], ["@rpath/missing.guest.prx"]))
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [("AAAAAAAAAAA", ""), ("CCCCCCCCCCC", "")])
        registry.with_name("game.needed.json").write_text(json.dumps(["libSceA.sprx"]))
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (0, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["unverified_macho_modules"], ["libSceFios2.prx.guest.prx"])
        self.assertIn("Native Mach-O guest module imports and dependencies were not checked", out)
        records = {record["nid"]: record for record in data["imports"]}
        self.assertEqual((records["AAAAAAAAAAA"]["class"], records["AAAAAAAAAAA"]["providers"]), ("implemented", ["libSceA.prx"]))
        self.assertEqual((records["CCCCCCCCCCC"]["class"], records["CCCCCCCCCCC"]["providers"]), ("implemented", ["libSceFios2.prx.guest.prx"]))

    def test_original_elf_and_converted_macos_module_are_both_read(self):
        modules = self.work.modules
        (modules / "libSceA.prx").write_bytes(build_elf([("AAAAAAAAAAA", 1, GLOBAL_FUNCTION)]))
        (modules / "libSceA.prx.guest.prx").write_bytes(build_macho(["BBBBBBBBBBB"]))
        imports, exports, _, identities = import_audit.read_modules([modules])
        self.assertEqual(set(imports), {"libSceA.prx", "libSceA.prx.guest.prx"})
        self.assertEqual(exports["BBBBBBBBBBB"], ["libSceA.prx.guest.prx"])
        self.assertEqual(set(identities), set(imports))

    def test_macos_audit_does_not_credit_export_missing_from_converted_module(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_macho(["AAAAAAAAAAA"]))
        (work.modules / "example.prx").write_bytes(build_elf([("CCCCCCCCCCC", 0xfff1, GLOBAL_FUNCTION), ("EEEEEEEEEEE", 1, GLOBAL_FUNCTION)]))
        (work.modules / "example.prx.guest.prx").write_bytes(build_macho(["DDDDDDDDDDD", "EEEEEEEEEEE"]))
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [("CCCCCCCCCCC", ""), ("DDDDDDDDDDD", ""), ("EEEEEEEEEEE", "example.prx")])
        code, _, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        records = {record["nid"]: record for record in json.loads(result.read_text())["imports"]}
        self.assertEqual(records["CCCCCCCCCCC"]["class"], "absent")
        self.assertEqual(records["DDDDDDDDDDD"]["class"], "implemented")
        self.assertEqual(records["EEEEEEEEEEE"]["class"], "module")

    def test_macos_audit_refuses_windows_guest_module(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_macho(["AAAAAAAAAAA"]))
        (work.modules / "mac.prx.guest.prx").write_bytes(build_macho(["BBBBBBBBBBB"]))
        (work.modules / "windows.prx.guest.prx").write_bytes(build_pe(["CCCCCCCCCCC"]))
        registry = work.root / "game.registry.json"
        write_registry(registry, [("CCCCCCCCCCC", "")])
        code, _, err = work.run(registry)
        self.assertEqual(code, 2)
        self.assertIn("PE guest modules cannot be audited with Mach-O guest modules", err)
        (work.modules / "mac.prx.guest.prx").unlink()
        code, _, err = work.run(registry)
        self.assertEqual(code, 2)
        self.assertIn("PE guest modules cannot be audited with Mach-O guest modules or libraries", err)

    def test_macos_identity_match_checks_converted_exports(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_macho([]))
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [("CCCCCCCCCCC", "Alias.prx")])
        original = work.modules / "Game.prx"
        converted = work.modules / "Game.prx.guest.prx"
        for identity in ({"soname": "Alias.prx"}, {"declared": ("Alias",)}):
            original.write_bytes(build_identified_module([("CCCCCCCCCCC", 1, GLOBAL_FUNCTION)], **identity))
            for names, expected in (([], "absent"), (["CCCCCCCCCCC"], "module")):
                with self.subTest(identity=identity, names=names):
                    converted.write_bytes(build_macho(names))
                    code, _, err = work.run(registry, "--json", str(result))
                    self.assertEqual((code, err), (1 if not names else 0, ""))
                    record, = json.loads(result.read_text())["imports"]
                    self.assertEqual(record["class"], expected)

    def test_macos_guest_name_import_requires_literal_export(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_macho([]))
        name = "strlen"
        nid = nid_names.compute_nid(name)
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        original = work.modules / "example.prx"
        converted = work.modules / "example.prx.guest.prx"
        for paired in (False, True):
            if paired:
                original.write_bytes(build_elf([(name, 1, GLOBAL_FUNCTION), (nid, 1, GLOBAL_FUNCTION)]))
            for exports, weak, mismatch in (([nid], False, True), ([nid], True, True), ([name], False, False)):
                with self.subTest(paired=paired, exports=exports, weak=weak):
                    converted.write_bytes(build_macho(exports))
                    write_registry(registry, [(name, "example.prx", weak)])
                    code, _, err = work.run(registry, "--json", str(result))
                    self.assertEqual((code, err), (int(mismatch), ""))
                    data = json.loads(result.read_text())
                    record, = data["imports"]
                    self.assertIs(record["symbol_mismatch"], mismatch)
                    self.assertEqual(data["stops"][0]["nid"], name if mismatch and not weak else None)

    def test_macos_guest_module_name_import_requires_literal_export(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_macho([]))
        (work.modules / "consumer.prx").write_bytes(build_elf([("strlen", 0, GLOBAL_FUNCTION)], ["provider.prx"]))
        (work.modules / "consumer.prx.guest.prx").write_bytes(build_macho([]))
        provider = work.modules / "provider.prx.guest.prx"
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [])
        for exports, mismatch in (([nid_names.compute_nid("strlen")], True), (["strlen"], False)):
            with self.subTest(exports=exports):
                provider.write_bytes(build_macho(exports))
                code, _, err = work.run(registry, "--json", str(result))
                self.assertEqual((code, err), (int(mismatch), ""))
                record, = json.loads(result.read_text())["imports"]
                self.assertIs(record["symbol_mismatch"], mismatch)

    def test_windows_and_linux_audits_refuse_macos_guest_module(self):
        work = self.work
        (work.modules / "libSceFios2.prx.guest.prx").write_bytes(build_macho(["CCCCCCCCCCC"]))
        registry = work.root / "game.registry.json"
        write_registry(registry, [("AAAAAAAAAAA", ""), ("CCCCCCCCCCC", "")])
        registry.with_name("game.needed.json").write_text(json.dumps(["libSceA.sprx"]))
        for host, mixed in ((build_pe(["AAAAAAAAAAA"]), False), (exporting("AAAAAAAAAAA"), False),
                            (build_pe(["AAAAAAAAAAA"]), True), (exporting("AAAAAAAAAAA"), True)):
            with self.subTest(magic=host[:4], mixed=mixed):
                (work.libs / "libSceA.prx").write_bytes(host)
                other = work.libs / "libSceB.prx"
                if mixed:
                    other.write_bytes(build_macho(["BBBBBBBBBBB"]))
                else:
                    other.unlink(missing_ok=True)
                code, _, err = work.run(registry)
                self.assertEqual(code, 2)
                self.assertIn("Mach-O guest modules cannot be audited with PE or ELF libraries", err)

    def test_unscoped_windows_imports_resolve_only_in_searched_libraries(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_pe(["AAAAAAAAAAA"]))
        (work.libs / "libSceAForNeo.prx").write_bytes(build_pe(["BBBBBBBBBBB", "CCCCCCCCCCC"]))
        (work.modules / "libSceFios2.prx.guest.prx").write_bytes(build_pe(["CCCCCCCCCCC"]))
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [("AAAAAAAAAAA", ""), ("BBBBBBBBBBB", ""), ("CCCCCCCCCCC", "")])
        registry.with_name("game.needed.json").write_text(json.dumps(["libSceA.sprx"]))
        code, out, err = work.run(registry, "--json", str(result))
        self.assertNotIn("Native Mach-O guest module imports and dependencies were not checked", out)
        self.assertEqual((code, err), (1, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["unverified_macho_modules"], [])
        records = {record["nid"]: record for record in data["imports"]}
        self.assertEqual((records["AAAAAAAAAAA"]["class"], records["AAAAAAAAAAA"]["providers"]), ("implemented", ["libSceA.prx"]))
        self.assertEqual((records["BBBBBBBBBBB"]["class"], records["BBBBBBBBBBB"]["providers"]), ("absent", []))
        self.assertEqual((records["CCCCCCCCCCC"]["class"], records["CCCCCCCCCCC"]["providers"]), ("implemented", ["libSceFios2.prx.guest.prx"]))
        self.assertEqual(records["BBBBBBBBBBB"]["unsearched_providers"], ["libSceAForNeo.prx"])
        self.assertEqual(records["AAAAAAAAAAA"]["unsearched_providers"], [])
        self.assertEqual(records["CCCCCCCCCCC"]["unsearched_providers"], [])
        self.assertEqual(data["unsearched_providers"], {"libSceAForNeo.prx": 1})
        self.assertEqual(data["stops"][0]["nid"], "BBBBBBBBBBB")
        self.assertIn("  libSceAForNeo.prx: 1 imports", out)

    def test_unscoped_windows_imports_search_the_kernel_family_and_libc(self):
        work = self.work
        for name, nid in (("libkernel.prx", "KKKKKKKKKKK"), ("libkernel_sys.prx", "SSSSSSSSSSS"), ("libkernel_web.prx", "WWWWWWWWWWW"),
                          ("libc.prx", "CCCCCCCCCCC"), ("libSceLibcInternal.prx", "IIIIIIIIIII")):
            (work.libs / name).write_bytes(build_pe([nid]))
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [("SSSSSSSSSSS", ""), ("WWWWWWWWWWW", ""), ("CCCCCCCCCCC", "")])
        for needed, expected in ((["libkernel_sys.sprx"], ("implemented", "implemented", "implemented")),
                                 (["libSceLibcInternal.prx"], ("absent", "absent", "implemented")),
                                 (["libSceLibcInternal.sprx"], ("absent", "absent", "implemented"))):
            with self.subTest(needed=needed):
                registry.with_name("game.needed.json").write_text(json.dumps(needed))
                code, _, err = work.run(registry, "--json", str(result))
                self.assertEqual(err, "")
                classes = {record["nid"]: record["class"] for record in json.loads(result.read_text())["imports"]}
                self.assertEqual((classes["SSSSSSSSSSS"], classes["WWWWWWWWWWW"], classes["CCCCCCCCCCC"]), expected)
                self.assertEqual(code, 0 if expected[0] == "implemented" else 1)

    def test_named_windows_host_ignores_unrelated_exports(self):
        work = self.work
        host, other = "host.prx", "other.prx"
        (work.libs / host).write_bytes(build_pe([]))
        (work.libs / other).write_bytes(build_pe(["shared"]))
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [("shared", host, True), ("shared", ""), ("shared", "host.sprx")])
        for needed in ([host], [host, other]):
            with self.subTest(needed=needed):
                import_audit.needed_registry_path(registry).write_text(json.dumps(needed))
                code, out, err = work.run(registry, "--json", str(report))
                self.assertEqual((code, err), (1, ""))
                data = json.loads(report.read_text())
                records = {record["library"]: record for record in data["imports"]}
                for owner in (host, "host.sprx"):
                    record = records[owner]
                    self.assertEqual((record["class"], record["providers"], record["unsearched_providers"]), ("absent", [], [other]))
                self.assertTrue(records[host]["weak"])
                self.assertEqual(records[""]["providers"], [other] if other in needed else [])
                self.assertEqual(data["stops"][0]["library"], "host.sprx" if other in needed else "")
                self.assertEqual(data["unsearched_providers"], {other: 2 if other in needed else 3})
                self.assertIn("outside the Windows search scope", out)

    def test_named_windows_host_search_boundaries(self):
        host, other, libc = "host.prx", "other.prx", "libc.prx"
        kernel, sibling = "libkernel.prx", "libkernel_sys.prx"
        internal = "libSceLibcInternal.prx"
        windows = {host, other, libc, kernel, sibling, internal}
        for owner, needed, providers, expected in (
                (host, [], [other], [other]),
                (host, [other], [other], [other]),
                (host, [host], [other, "elf.prx"], [other, "elf.prx"]),
                (host, [host, libc], [libc, other], [libc, other]),
                (host, [host, kernel], [sibling], []),
                ("libkernel.sprx", [kernel], [sibling], [sibling]),
                (kernel, [kernel, other], [other], []),
                ("libSceLibcInternal.sprx", [internal], [other], [other])):
            with self.subTest(owner=owner, needed=needed, providers=providers):
                records, _ = import_audit.audit([("shared", owner, False)], {"shared": providers}, {}, windows, set(),
                                                needed_libraries=needed, windows_libraries=windows)
                self.assertEqual(records[0]["providers"], sorted(expected))

    def test_named_windows_host_retries_and_platform_resolver(self):
        host, other = "host.prx", "other.prx"
        resolver = nid_names.compute_nid("__tls_get_addr")
        exports = {"shared": [other], nid_names.compute_nid("shared"): [host], resolver: [other]}
        imports = [(resolver, host, False), ("shared", host, False)]
        records, _ = import_audit.audit(imports, exports, {}, {host, other}, {"side.prx.guest.prx"},
                                        needed_libraries=[host], windows_libraries={host, other})
        by_nid = {record["nid"]: record for record in records}
        self.assertEqual(by_nid[resolver]["providers"], [other])
        self.assertEqual(by_nid["shared"]["unsearched_providers"], [])
        self.assertTrue(by_nid["shared"]["symbol_mismatch"])
        self.assertEqual(by_nid["shared"]["providers"], [host])
        self.assertEqual(import_audit.current_stop(imports, records)["nid"], "shared")

    def test_unscoped_windows_name_fallback_skips_unsearched_literal_exports(self):
        work = self.work
        name, nid = "strlen", nid_names.compute_nid("strlen")
        (work.libs / "libc.prx").write_bytes(build_pe([nid]))
        (work.libs / "libkernel_web.prx").write_bytes(build_pe(["WWWWWWWWWWW"]))
        (work.libs / "libSceOther.prx").write_bytes(build_pe([name]))
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [(name, "")])
        registry.with_name("game.needed.json").write_text(json.dumps(["libkernel_web.sprx"]))
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (0, ""))
        record = json.loads(result.read_text())["imports"][0]
        self.assertEqual((record["class"], record["providers"], record["unsearched_providers"], record["symbol_mismatch"]), ("implemented", ["libc.prx"], [], False))

    def test_windows_host_libc_lookup_requires_a_dependency(self):
        work = self.work
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        owner, libc = "host.prx", "LibC.prx"
        (work.libs / owner).write_bytes(build_pe_with_imports(["libc.prx"]))
        (work.libs / libc).write_bytes(build_pe(sorted(["optional", "shared", nid_names.compute_nid("hashed")])))
        write_registry(registry, [("optional", owner, True), ("shared", owner), ("hashed", owner)])
        import_audit.needed_registry_path(registry).write_text(json.dumps([owner]))
        code, out, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(report.read_text())
        self.assertEqual(data["stops"][0]["nid"], "shared")
        self.assertEqual(data["unsearched_providers"], {libc: 3})
        for row in data["imports"]:
            self.assertEqual((row["class"], row["providers"], row["unsearched_providers"]), ("absent", [], [libc]))
        self.assertIn("  LibC.prx: 3 imports", out)

    def test_windows_host_libc_lookup_distinguishes_direct_imports_from_fallbacks(self):
        owner, libc, mixed = "host.prx", "libc.prx", "LibC.prx"
        libraries = {owner, libc, "libkernel.prx", "libSceLibcInternal.prx"}
        cases = ((owner, [], [libc]), (owner, [owner, libc], [libc]), (owner, [owner, "libc.sprx"], [libc]),
                 (owner, [owner, "libkernel.prx"], [libc]), (owner, [owner, "libSceLibcInternal.sprx"], [libc]),
                 (owner, [owner, mixed], []), (mixed, [mixed], [libc]), ("", [owner, mixed], [libc]))
        for library, needed, expected in cases:
            with self.subTest(library=library, needed=needed):
                rows, _ = import_audit.audit([("shared", library, False)], {"shared": [libc]}, {}, libraries, set(),
                                             needed_libraries=needed, windows_libraries=libraries)
                self.assertEqual(rows[0]["providers"], expected)

    def test_windows_host_libc_lookup_pools_companions(self):
        work = self.work
        (work.libs / "host.prx").write_bytes(build_pe([]))
        (work.libs / "libc.prx").write_bytes(build_pe(["shared"]))
        game, module = work.root / "game.registry.json", work.root / "game.module.registry.json"
        write_registry(game, [("shared", "host.prx")])
        write_registry(module, [])
        import_audit.needed_registry_path(game).write_text(json.dumps(["host.prx"]))
        import_audit.needed_registry_path(module).write_text(json.dumps(["libc.prx"]))
        self.assertEqual(work.run(game)[0], 1)
        self.assertEqual(work.run(game, registries=[module])[0], 0)

    def test_named_nid_fallback_preserves_stub_and_library_classification(self):
        nid = nid_names.compute_nid(MESSAGE_NAME)
        imports = [(MESSAGE_NAME, "libSceOther.prx", False)]
        records, missing = import_audit.audit(imports, {nid: ["libSceMsgDialog.prx"]},
                                             {("libSceMsgDialog.prx", nid): MESSAGE_NAME},
                                             {"libSceMsgDialog.prx", "libSceOther.prx"}, set())
        self.assertEqual(missing, {})
        self.assertEqual(records[0]["class"], "stub")
        self.assertEqual(records[0]["nid"], MESSAGE_NAME)
        self.assertEqual(records[0]["name"], MESSAGE_NAME)
        self.assertTrue(records[0]["library_mismatch"])

    def test_literal_exports_take_precedence_over_nid_fallback(self):
        imports = [("strlen", "", False)]
        stubs = {("literal.prx", "strlen"): "strlen"}
        exports = {"strlen": ["literal.prx"], "j4ViWNHEgww": ["libc.prx"]}
        records, _ = import_audit.audit(imports, exports, stubs, set(exports), set())
        self.assertEqual(records[0]["class"], "stub")
        self.assertEqual(records[0]["providers"], ["literal.prx"])
        module_imports = {"guest.so": ([("strlen", False)], [])}
        records, _ = import_audit.audit([], {"j4ViWNHEgww": ["libc.prx"]}, {},
                                       {"libc.prx"}, set(module_imports), module_imports,
                                       {"strlen": ["other.so"]})
        self.assertEqual(records[0]["providers"], ["other.so"])
        records, _ = import_audit.audit([], {"j4ViWNHEgww": ["libc.prx"]}, {},
                                       {"libc.prx"}, set(module_imports), module_imports)
        self.assertEqual(records[0]["class"], "implemented")
        self.assertEqual(records[0]["providers"], ["libc.prx"])

    def test_empty_and_control_character_imports_remain_invalid(self):
        registry = self.work.root / "homebrew.registry.json"
        for name in ("", "#A#B", "bad\x00name", "bad\nname", "bad\x7fname", "bad name"):
            with self.subTest(name=name):
                write_registry(registry, [(name, "")])
                with self.assertRaisesRegex(import_audit.AuditError, "invalid import symbol"):
                    import_audit.read_registry(registry)

    def test_lone_surrogate_registry_import_is_invalid(self):
        registry = self.work.root / "homebrew.registry.json"
        registry.write_text('[{"nid": "bad\\ud800name", "library": ""}]\n', encoding="utf-8")
        with self.assertRaisesRegex(import_audit.AuditError, "invalid import symbol"):
            import_audit.read_registry(registry)

    def test_module_import_name_that_is_not_utf8_is_absent(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        image = build_elf([("AAAAAAAAAAA", 0, GLOBAL_FUNCTION), ("bad_name", 0, GLOBAL_FUNCTION)], ["libSceA.prx"])
        (work.modules / "main.prx").write_bytes(image.replace(b"bad_name", b"bad\xffname"))
        registry = work.root / "game.json"
        write_registry(registry, [])
        result = work.root / "audit.json"
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["unique_by_class"], {"implemented": 1, "partial": 0, "stub": 0, "absent": 1, "module": 0})
        record = next(record for record in data["imports"] if record["class"] == "absent")
        self.assertEqual((record["nid"], record["providers"], record["symbol_mismatch"]), ("bad\udcffname", [], False))

    def test_failed_json_write_preserves_existing_report_and_leaves_no_partial_report(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "game.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        output = work.root / "audit.json"
        previous = b'{"previous": "complete report"}\n'

        def disk_full(path, content, **kwargs):
            with path.open("w", encoding="utf-8") as handle:
                handle.write(content[:24])
            raise OSError(28, "No space left on device", str(path))

        for exists in (True, False):
            with self.subTest(existing_report=exists):
                if exists:
                    output.write_bytes(previous)
                else:
                    output.unlink(missing_ok=True)
                files = set(work.root.iterdir())
                with patch.object(Path, "write_text", disk_full):
                    code, out, err = work.run(registry, "--json", str(output))
                self.assertEqual((code, out), (2, ""))
                self.assertIn("No space left on device", err)
                self.assertEqual(set(work.root.iterdir()), files)
                if exists:
                    self.assertEqual(output.read_bytes(), previous)
                else:
                    self.assertFalse(output.exists())

    def test_failed_json_replacement_preserves_report_and_cleans_staging(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "game.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        output = work.root / "audit.json"
        previous = b'{"previous": "complete report"}\n'
        output.write_bytes(previous)
        files = set(work.root.iterdir())
        replacement = (patch.object(import_audit.os, "replace", side_effect=PermissionError(13, "Permission denied", str(output)))
                       if os.name == "nt" else
                       patch.object(Path, "replace", side_effect=PermissionError(13, "Permission denied", str(output))))
        with replacement:
            code, out, err = work.run(registry, "--json", str(output))
        self.assertEqual((code, out), (2, ""))
        self.assertIn("Permission denied", err)
        self.assertEqual(output.read_bytes(), previous)
        self.assertEqual(set(work.root.iterdir()), files)

    def test_successful_json_write_replaces_complete_report_without_staging_files(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "game.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        output = work.root / "audit.json"
        output.write_text("old report", encoding="utf-8")
        files = set(work.root.iterdir())
        code, _, err = work.run(registry, "--json", str(output))
        self.assertEqual((code, err), (0, ""))
        self.assertEqual(json.loads(output.read_text(encoding="utf-8"))["unique_by_class"]["implemented"], 1)
        self.assertEqual(set(work.root.iterdir()), files)

    @unittest.skipUnless(sys.platform == "win32", "Windows read-only replacement behavior")
    def test_read_only_json_report_stays_intact_without_a_read_only_temporary(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "game.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        output = work.root / "audit.json"
        previous = b'{"previous": "complete report"}\n'
        output.write_bytes(previous)
        files = set(work.root.iterdir())
        output.chmod(0o444)
        try:
            code, out, err = work.run(registry, "--json", str(output))
            self.assertEqual((code, out), (2, ""))
            self.assertIn("FAIL:", err)
            self.assertEqual(output.read_bytes(), previous)
            self.assertEqual(set(work.root.iterdir()), files)
        finally:
            output.chmod(0o666)

    def test_json_report_symlink_keeps_its_target(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "game.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        target = work.root / "actual-report.json"
        target.write_text("old report", encoding="utf-8")
        output = work.root / "audit.json"
        try:
            output.symlink_to(target.name)
        except (OSError, NotImplementedError) as error:
            self.skipTest(str(error))
        files = set(work.root.iterdir())
        code, _, err = work.run(registry, "--json", str(output))
        self.assertEqual((code, err), (0, ""))
        self.assertTrue(output.is_symlink())
        self.assertEqual(json.loads(target.read_text(encoding="utf-8"))["unique_imports"], 1)
        self.assertEqual(set(work.root.iterdir()), files)

    def test_json_directory_error_preserves_the_supplied_path(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "game.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        output = work.modules / ".." / work.modules.name
        self.assertNotEqual(str(output), str(output.resolve()))
        files = set(work.root.iterdir())
        code, out, err = work.run(registry, "--json", str(output))
        self.assertEqual((code, out), (2, ""))
        self.assertEqual(err, f"FAIL: {output}: JSON output is a directory\n")
        self.assertEqual(set(work.root.iterdir()), files)

    def test_long_json_filename_can_be_written_and_replaced(self):
        directory = self.work.root
        output = directory / ("a" * 245 + ".json")
        native_output = import_audit.windows_extended_path(output) if os.name == "nt" else output
        self.addCleanup(os.unlink, native_output)
        files = {path.name for path in directory.iterdir()}
        for result in ({"complete": True}, {"complete": False}):
            import_audit.write_json(output, result)
            with open(native_output, encoding="utf-8") as report:
                self.assertEqual(json.load(report), result)
            self.assertEqual({path.name for path in directory.iterdir()}, files | {output.name})

    @unittest.skipUnless(os.name == "posix", "POSIX report permissions")
    def test_new_json_report_permissions_follow_the_process_umask(self):
        script = "\n".join([
            "import os, sys",
            "from pathlib import Path",
            "sys.path.insert(0, sys.argv[1])",
            "import import_audit",
            "os.umask(int(sys.argv[4], 8))",
            "Path(sys.argv[3]).write_text('{}\\n', encoding='utf-8')",
            "import_audit.write_json(Path(sys.argv[2]), {'complete': True})",
        ])
        for mask, mode in ((0o022, 0o644), (0o002, 0o664), (0o077, 0o600)):
            with self.subTest(umask=oct(mask)):
                output = self.work.root / f"audit-{mask:o}.json"
                reference = self.work.root / f"plain-{mask:o}.json"
                files = set(self.work.root.iterdir())
                completed = subprocess.run([sys.executable, "-c", script, str(import_audit.ROOT / "tools"), str(output), str(reference), oct(mask)], capture_output=True, text=True)
                self.assertEqual(completed.returncode, 0, completed.stderr)
                self.assertEqual(stat.S_IMODE(output.stat().st_mode), mode)
                self.assertEqual(stat.S_IMODE(output.stat().st_mode), stat.S_IMODE(reference.stat().st_mode))
                self.assertEqual(json.loads(output.read_text(encoding="utf-8")), {"complete": True})
                self.assertEqual(set(self.work.root.iterdir()), files | {output, reference})

    @unittest.skipUnless(os.name == "posix", "POSIX report permissions")
    def test_existing_json_report_permissions_are_preserved(self):
        output = self.work.root / "audit.json"
        for mode in (0o600, 0o640, 0o664):
            with self.subTest(mode=oct(mode)):
                output.write_text("old report", encoding="utf-8")
                output.chmod(mode)
                files = set(self.work.root.iterdir())
                import_audit.write_json(output, {"complete": True})
                self.assertEqual(stat.S_IMODE(output.stat().st_mode), mode)
                self.assertEqual(json.loads(output.read_text(encoding="utf-8")), {"complete": True})
                self.assertEqual(set(self.work.root.iterdir()), files)

    def test_classification_accounts_for_every_reference(self):
        work = self.work
        (work.libs / "libSceMsgDialog.prx").write_bytes(build_elf([
            (MESSAGE_NID, 1, GLOBAL_FUNCTION), ("AAAAAAAAAAA", 1, GLOBAL_FUNCTION), ("BBBBBBBBBBB", 1, GLOBAL_FUNCTION),
            ("UNDEFINED11", 0, GLOBAL_FUNCTION), ("LOCALLOCAL1", 1, LOCAL_FUNCTION)]))
        (work.libs / "libc.prx").write_bytes(exporting("CCCCCCCCCCC"))
        (work.modules / "libSceNpCppWebApi.prx").write_bytes(exporting("EEEEEEEEEEE"))
        write_source(work.source, "libSceMsgDialog", STUB_SOURCE.format(name=MESSAGE_NAME) + 'APS5_EXPORT("BBBBBBBBBBB", sceFooUnknown_B);\n' + STUB_SOURCE.format(name="sceFooUnknown_B"))
        registry = work.root / "game.registry.json"
        write_registry(registry, [
            (MESSAGE_NID + "#A#B", "libSceMsgDialog.prx"), (MESSAGE_NID, "libSceMsgDialog.prx"),
            ("AAAAAAAAAAA", "libSceMsgDialog.prx"), ("BBBBBBBBBBB", "libSceMsgDialog.prx"),
            ("DDDDDDDDDDD", "libSceMsgDialog.prx"), ("EEEEEEEEEEE", "libSceNpCppWebApi.prx"),
            ("CCCCCCCCCCC", "libSceFoo.prx"), ("AAAAAAAAAAA", "libSceOther.prx"),
            ("UNDEFINED11", "libSceMsgDialog.prx"), ("LOCALLOCAL1", "libSceMsgDialog.prx")])
        result = work.root / "audit.json"
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["references"], 10)
        self.assertEqual(data["unique_imports"], 9)
        self.assertEqual(data["unique_by_class"], {"implemented": 3, "partial": 0, "stub": 2, "absent": 3, "module": 1})
        self.assertEqual(data["references_by_class"], {"implemented": 3, "partial": 0, "stub": 3, "absent": 3, "module": 1})
        self.assertEqual(data["missing_libraries"], {"libSceFoo.prx": 1, "libSceOther.prx": 1})
        self.assertEqual(data["library_mismatch"], 1)
        kinds = {(record["nid"], record["library"]): record["class"] for record in data["imports"]}
        self.assertEqual(kinds[(MESSAGE_NID, "libSceMsgDialog.prx")], "stub")
        self.assertEqual(kinds[("BBBBBBBBBBB", "libSceMsgDialog.prx")], "stub")
        self.assertEqual(kinds[("UNDEFINED11", "libSceMsgDialog.prx")], "absent")
        self.assertEqual(kinds[("LOCALLOCAL1", "libSceMsgDialog.prx")], "absent")
        self.assertEqual(kinds[("EEEEEEEEEEE", "libSceNpCppWebApi.prx")], "module")
        self.assertIn(f"{MESSAGE_NID}  {MESSAGE_NAME}", out)
        self.assertIn("DDDDDDDDDDD", out)

    def test_module_imports_are_audited(self):
        work = self.work
        stub = nid_names.compute_nid("sceModuleStub")
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        (work.libs / "libSceB.prx").write_bytes(exporting(stub))
        write_source(work.source, "libSceB", STUB_SOURCE.format(name="sceModuleStub"))
        (work.modules / "sibling.prx").write_bytes(exporting("BBBBBBBBBBB"))
        (work.modules / "main.prx").write_bytes(build_elf([
            ("AAAAAAAAAAA", 0, GLOBAL_FUNCTION), ("BBBBBBBBBBB", 0, GLOBAL_FUNCTION),
            (stub, 0, GLOBAL_FUNCTION), ("EEEEEEEEEEE", 0, GLOBAL_FUNCTION)], ["libSceA.prx", "sibling.prx"]))
        registry = work.root / "game.json"
        write_registry(registry, [])
        result = work.root / "audit.json"
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["references"], 4)
        self.assertEqual(data["unique_by_class"], {"implemented": 2, "partial": 0, "stub": 1, "absent": 1, "module": 0})
        self.assertEqual(data["missing_libraries"], {})
        records = {(record["nid"], record["module"]): record for record in data["imports"]}
        self.assertEqual(records[("AAAAAAAAAAA", "main.prx")]["class"], "implemented")
        self.assertEqual(records[("AAAAAAAAAAA", "main.prx")]["providers"], ["libSceA.prx"])
        self.assertEqual(records[("BBBBBBBBBBB", "main.prx")]["class"], "implemented")
        self.assertEqual(records[("BBBBBBBBBBB", "main.prx")]["providers"], ["sibling.prx"])
        self.assertEqual(records[(stub, "main.prx")]["class"], "stub")
        self.assertEqual(records[(stub, "main.prx")]["name"], "sceModuleStub")
        self.assertEqual(records[("EEEEEEEEEEE", "main.prx")]["class"], "absent")
        self.assertIn("[library not named]", out)
        self.assertIn("EEEEEEEEEEE  (imported by main.prx)", out)

    def test_a_passed_module_registry_replaces_the_module_file_imports(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        (work.modules / "main.prx").write_bytes(build_elf([
            ("AAAAAAAAAAA", 0, GLOBAL_FUNCTION), ("EEEEEEEEEEE", 0, GLOBAL_FUNCTION), ("MMMMMMMMMMM", 1, GLOBAL_FUNCTION)],
            ["libSceA.prx", "libSceMissing.prx"]))
        files = {"linux.prx.guest.prx": "GGGGGGGGGGG", "lib.c.prx": "LLLLLLLLLLL", "c.prx": "CCCCCCCCCCC", "n.prx": "NNNNNNNNNNN",
                 "d.prx": "DDDDDDDDDDD", "game.d.prx": "KKKKKKKKKKK", "f.prx": "FFFFFFFFFFF"}
        for name, nid in files.items():
            (work.modules / name).write_bytes(build_elf([(nid, 0, GLOBAL_FUNCTION)]))
        executable = work.root / "my.game.registry.json"
        write_registry(executable, [("MMMMMMMMMMM", "main.prx")])
        covered = ("main.prx", "linux.prx", "lib.c.prx", "bin.prx", "d.prx", "x.f.prx")
        registries = [work.root / f"my.game.{name}.guest.prx.registry.json" for name in covered]
        write_registry(registries[0], [("AAAAAAAAAAA", "libSceA.prx"), ("AAAAAAAAAAA", "libSceA.prx")])
        for registry in registries[1:]:
            write_registry(registry, [])
        result = work.root / "audit.json"
        code, out, err = work.run(executable, "--json", str(result), registries=registries)
        self.assertEqual((code, err), (1, ""))
        data = json.loads(result.read_text())
        records = {(record["nid"], record["library"], record.get("module")): record for record in data["imports"]}
        self.assertEqual(sorted(records, key=str), sorted([
            ("MMMMMMMMMMM", "main.prx", None), ("AAAAAAAAAAA", "libSceA.prx", None), ("CCCCCCCCCCC", None, "c.prx"),
            ("NNNNNNNNNNN", None, "n.prx"), ("KKKKKKKKKKK", None, "game.d.prx"), ("FFFFFFFFFFF", None, "f.prx")], key=str))
        self.assertEqual(data["references"], 7)
        self.assertEqual(records[("AAAAAAAAAAA", "libSceA.prx", None)]["references"], 2)
        self.assertEqual(records[("MMMMMMMMMMM", "main.prx", None)]["providers"], ["main.prx"])
        self.assertEqual(data["missing_libraries"], {"libSceMissing.prx": 0})
        code, out, err = work.run(registries[0], "--json", str(result), registries=registries[1:])
        self.assertEqual(json.loads(result.read_text())["references"], 2 + 2 + len(files))

    def test_guest_provider_origin_survives_host_stub_collision(self):
        work = self.work
        name, nid = "sceSynthetic", nid_names.compute_nid("sceSynthetic")
        library = "libSceSynthetic.prx"
        write_source(work.source, "libSceSynthetic", STUB_SOURCE.format(name=name))
        (work.libs / library).write_bytes(exporting(nid))
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [(nid, library), (nid, library, True)])
        for filename in (library, "libSceSynthetic.sprx", "libSceSynthetic.suprx",
                         "libSceSynthetic.debug_prx", library + ".guest.prx"):
            with self.subTest(filename=filename):
                provider = work.modules / filename
                provider.write_bytes(exporting(nid))
                (work.modules / "consumer.prx").write_bytes(build_elf(
                    [(nid, 0, GLOBAL_FUNCTION), (name, 0, 0x22)], [library]))
                result = subprocess.run(
                    [sys.executable, str(Path(import_audit.__file__)), str(registry),
                     "--libs", str(work.libs), "--modules", str(work.modules),
                     "--source", str(work.source), "--strict-stubs", "--strict-providers",
                     "--json", str(report)], capture_output=True, text=True, timeout=20)
                provider.unlink()
                self.assertEqual((result.returncode, result.stderr), (0, ""), result.stdout)
                data = json.loads(report.read_text())
                self.assertEqual(data["references"], 4)
                self.assertEqual(data["references_by_class"],
                                 {"implemented": 2, "partial": 0, "stub": 0, "absent": 0, "module": 2})
                self.assertEqual(data["missing_libraries"], {})
                self.assertEqual(data["symbol_mismatch"], 0)
                records = {(record["nid"], record.get("module")): record for record in data["imports"]}
                self.assertFalse(records[(nid, None)]["weak"])
                self.assertTrue(records[(name, "consumer.prx")]["weak"])
                self.assertIn(filename, records[(nid, "consumer.prx")]["providers"])
                self.assertTrue(all(record["name"] is None for record in data["imports"]))
        code, _, err = work.run(registry, "--strict-stubs", "--json", str(report))
        self.assertEqual((code, err), (1, ""))
        self.assertEqual(json.loads(report.read_text())["references_by_class"]["stub"], 4)
        (work.libs / library).unlink()
        (work.libs / "libc.prx").write_bytes(exporting())
        (work.modules / library).write_bytes(exporting(nid))
        code, _, err = work.run(registry, "--strict-stubs", "--json", str(report))
        self.assertEqual((code, err), (0, ""))
        self.assertEqual(json.loads(report.read_text())["references"], 4)

    def test_named_windows_stub_is_not_hidden_by_other_providers(self):
        work = self.work
        name = "sceSynthetic"
        nid = nid_names.compute_nid(name)
        stub = "libSceStub.prx"
        other = "libSceOther.prx"
        write_source(work.source, "libSceStub", STUB_SOURCE.format(name=name))
        registry = work.root / "game.registry.json"
        report = work.root / "audit.json"
        import_audit.needed_registry_path(registry).write_text(json.dumps([stub, other]), encoding="utf-8")
        for format_name, image, named_class in (
                ("Windows", build_pe([nid]), "stub"),
                ("Linux", exporting(nid), "implemented")):
            for provider in (stub, other):
                (work.libs / provider).write_bytes(image)
            for library, expected in ((stub, named_class), ("libSceStub.sprx", named_class), ("", "implemented")):
                with self.subTest(format=format_name, library=library):
                    write_registry(registry, [(nid, library)])
                    code, _, err = work.run(registry, "--strict-stubs", "--json", str(report))
                    self.assertEqual((code, err), (int(expected == "stub"), ""))
                    record, = json.loads(report.read_text(encoding="utf-8"))["imports"]
                    self.assertEqual(record["class"], expected)
                    self.assertEqual(record["providers"], [other, stub])
                    self.assertEqual(record["name"], name if expected == "stub" else None)

    def test_guest_collision_requires_export_and_dependency_or_self(self):
        nid, library = "AAAAAAAAAAA", "libSceSynthetic.prx"
        stubs = {(library, nid): "sceSynthetic"}
        cases = (({}, [], "stub"),
                 ({nid: [library]}, [], "stub"),
                 ({"BBBBBBBBBBB": [library]}, [library], "stub"),
                 ({nid: ["other.prx"]}, [library], "stub"),
                 ({nid: [library]}, ["other.prx"], "stub"),
                 ({nid: [library]}, [library], "implemented"))
        for guest_exports, needed, expected in cases:
            for importer in ("consumer.prx", None):
                for partial in (frozenset(), frozenset({(library, nid)})):
                    with self.subTest(exports=guest_exports, needed=needed, importer=importer, partial=bool(partial)):
                        module_imports = {importer: ([(nid, False)], needed)} if importer else {}
                        records, _ = import_audit.audit(
                            [] if importer else [(nid, "", False)], {nid: [library]}, stubs, {library},
                            import_audit.ModuleNames({library, "other.prx", "consumer.prx"}),
                            module_imports, guest_exports, needed_libraries=needed, partial=partial)
                        self.assertEqual(records[0]["class"], "partial" if expected == "stub" and partial else expected)
                        self.assertEqual(records[0]["references"], 1)
        module_imports = {library: ([(nid, True)], [])}
        records, _ = import_audit.audit([], {nid: [library]}, stubs, {library},
                                       import_audit.ModuleNames({library}), module_imports, {nid: [library]})
        self.assertEqual(records[0]["class"], "implemented")
        self.assertTrue(records[0]["weak"])

    def test_linux_qualified_guest_import_requires_the_literal_export(self):
        work = self.work
        name, nid = "shared", nid_names.compute_nid("shared")
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        (work.libs / "other.prx").write_bytes(exporting(name))
        guest = work.modules / "Game.prx"
        for owner, identity in (("Game.prx", {}), ("Alias.prx", {"declared": ("Alias",)}), ("Alias.prx", {"soname": "Alias.prx"})):
            for request, export, weak, mismatch in ((name, nid, False, True), (name, nid, True, True),
                                                    (name, name, False, False), (nid, nid, False, False)):
                with self.subTest(owner=owner, identity=identity, request=request, export=export, weak=weak):
                    guest.write_bytes(build_identified_module([(export, 1, GLOBAL_FUNCTION)], **identity))
                    write_registry(registry, [(request, owner, weak)])
                    code, _, err = work.run(registry, "--json", str(report))
                    self.assertEqual((code, err), (int(mismatch), ""))
                    data = json.loads(report.read_text())
                    record, = data["imports"]
                    self.assertEqual((record["class"], record["providers"], record["symbol_mismatch"]), ("module", [guest.name], mismatch))
                    self.assertEqual((data["stops"][0]["nid"], data["missing_libraries"]), (name if mismatch and not weak else None, {}))

    def test_mixed_host_formats_do_not_infer_linux_guest_lookup(self):
        work = self.work
        (work.libs / "other.prx").write_bytes(exporting())
        (work.modules / "Game.prx").write_bytes(exporting(nid_names.compute_nid("shared")))
        registry = work.root / "game.registry.json"
        write_registry(registry, [("shared", "Game.prx")])
        for image in (build_pe([]), build_macho(["other"])):
            with self.subTest(magic=image[:4]):
                (work.libs / "second.prx").write_bytes(image)
                code, _, err = work.run(registry)
                self.assertEqual((code, err), (0, ""))

    def test_linux_needed_host_literal_precedes_a_guest_nid_only_export(self):
        work = self.work
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        (work.libs / "other.prx").write_bytes(exporting("shared"))
        (work.modules / "Game.prx").write_bytes(exporting(nid_names.compute_nid("shared")))
        write_registry(registry, [("shared", "Game.prx")])
        (work.root / "game.needed.json").write_text('["other.prx"]')
        code, _, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (0, ""))
        record, = json.loads(report.read_text())["imports"]
        self.assertEqual((record["providers"], record["symbol_mismatch"]), (["other.prx"], False))

    def test_linux_guest_literal_from_reachable_host_dependency(self):
        work = self.work
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [("shared", "Game.prx")])
        (work.root / "game.needed.json").write_text('["root.prx"]')
        (work.modules / "Game.prx").write_bytes(exporting(nid_names.compute_nid("shared")))
        (work.libs / "leaf.prx").write_bytes(build_sectionless_elf([("shared", 1, GLOBAL_FUNCTION)], ["$ORIGIN/root.prx"]))
        (work.libs / "mid.prx").write_bytes(build_sectionless_elf([], ["${ORIGIN}/leaf.prx"]))
        for dependency, runpath, found in (("$ORIGIN/mid.prx", "", True), ("leaf.prx", "$ORIGIN", True),
                                           ("leaf.prx", "", False), ("$ORIGIN/sub/leaf.prx", "", False)):
            with self.subTest(dependency=dependency, runpath=runpath):
                (work.libs / "root.prx").write_bytes(build_sectionless_elf(
                    [], [dependency], extra_dynamic=[(29, len(dependency) + 2)] if runpath else (), extra_strings=[runpath]))
                code, _, err = work.run(registry, "--json", str(report))
                self.assertEqual((code, err), (int(not found), ""))
                record, = json.loads(report.read_text())["imports"]
                self.assertEqual(record["providers"], ["leaf.prx" if found else "Game.prx"])
                self.assertEqual(record["symbol_mismatch"], not found)

    def test_linux_guest_literal_requires_the_host_to_load_its_dependencies(self):
        work = self.work
        registry = work.root / "game.registry.json"
        write_registry(registry, [("shared", "Game.prx")])
        (work.modules / "Game.prx").write_bytes(exporting("other"))
        (work.libs / "leaf.prx").write_bytes(build_sectionless_elf([], extra_dynamic=[(14, 1)], extra_strings=["leaf.prx"]))
        (work.libs / "first.prx").write_bytes(build_sectionless_elf([], ["$ORIGIN/leaf.prx"]))
        (work.libs / "mid.prx").write_bytes(build_sectionless_elf([], ["leaf.prx"]))
        for dependency, order, code in (("leaf.prx", ["root"], 1), ("$ORIGIN/mid.prx", ["root"], 1),
                                        ("$ORIGIN/leaf.prx", ["root"], 0), ("leaf.prx", ["first", "root"], 0),
                                        ("leaf.prx", ["root", "first"], 1), ("$ORIGIN/leaf.prx", ["mid", "root"], 1)):
            with self.subTest(dependency=dependency, order=order):
                (work.root / "game.needed.json").write_text(json.dumps([name + ".prx" for name in order]))
                (work.libs / "root.prx").write_bytes(build_sectionless_elf([("shared", 1, GLOBAL_FUNCTION)], [dependency]))
                self.assertEqual(work.run(registry)[0], code)

    def test_linux_guest_literal_inherits_rpath_but_not_runpath(self):
        work = self.work
        registry = work.root / "game.registry.json"
        write_registry(registry, [("shared", "Game.prx")])
        (work.modules / "Game.prx").write_bytes(exporting(nid_names.compute_nid("shared")))
        (work.libs / "leaf.prx").write_bytes(exporting("shared"))
        for tag, override, direct, code in ((15, False, False, 0), (29, False, False, 1),
                                            (15, True, False, 1), (15, False, True, 1)):
            with self.subTest(tag=tag, override=override, direct=direct):
                needed = ["root.prx", "mid.prx"] if direct else ["root.prx"]
                (work.root / "game.needed.json").write_text(json.dumps(needed))
                (work.libs / "root.prx").write_bytes(build_sectionless_elf(
                    [], ["mid.prx"], extra_dynamic=[(tag, len("mid.prx") + 2)], extra_strings=["$ORIGIN"]))
                (work.libs / "mid.prx").write_bytes(build_sectionless_elf(
                    [], ["leaf.prx"], extra_dynamic=[(29, len("leaf.prx") + 2)] if override else (), extra_strings=["$ORIGIN/sub"]))
                self.assertEqual(work.run(registry)[0], code)

    def test_linux_inherited_rpath_follows_first_needed_parent(self):
        work = self.work
        registry = work.root / "game.registry.json"
        write_registry(registry, [("shared", "Game.prx")])
        (work.root / "game.needed.json").write_text('["root.prx"]')
        (work.modules / "Game.prx").write_bytes(exporting(nid_names.compute_nid("shared")))
        (work.libs / "leaf.prx").write_bytes(exporting("shared"))
        (work.libs / "mid.prx").write_bytes(build_sectionless_elf([], ["leaf.prx"]))
        mid = "$ORIGIN/mid.prx"
        (work.libs / "a.prx").write_bytes(build_sectionless_elf([], [mid]))
        (work.libs / "z.prx").write_bytes(build_sectionless_elf(
            [], [mid], extra_dynamic=[(15, len(mid) + 2)], extra_strings=["$ORIGIN"]))
        for order, code in (("za", 0), ("az", 1)):
            with self.subTest(order=order):
                (work.libs / "root.prx").write_bytes(build_sectionless_elf([], [f"$ORIGIN/{name}.prx" for name in order]))
                self.assertEqual(work.run(registry)[0], code)

    def test_linux_guest_imports_use_the_host_dependencies_of_each_registry(self):
        work = self.work
        game, report = work.root / "game.registry.json", work.root / "audit.json"
        plugin = work.root / "game.plugin.prx.guest.prx.registry.json"
        sibling = work.root / "game.second.prx.guest.prx.registry.json"
        other = work.root / "other.registry.json"
        (work.libs / "leaf.prx").write_bytes(exporting("shared"))
        (work.modules / "Game.prx").write_bytes(exporting(nid_names.compute_nid("shared")))
        for path in (game, plugin, sibling, other):
            write_registry(path, [("shared", "Game.prx")])
        import_audit.needed_registry_path(plugin).write_text('["leaf.prx"]')
        import_audit.needed_registry_path(other).write_text('["leaf.prx"]')
        for paths in ((game, plugin, sibling), (sibling, plugin, game), (plugin, sibling), (plugin,), (other, game, sibling)):
            with self.subTest(paths=paths):
                code, _, err = work.run(paths[0], "--json", str(report), registries=paths[1:])
                self.assertEqual((code, err), (int(len(paths) > 1), ""))
                data = json.loads(report.read_text())
                self.assertEqual(data["references"], len(paths))
                self.assertEqual([stop["nid"] for stop in data["stops"]],
                                 [None if path in (plugin, other) else "shared" for path in paths])
                resolved, = [record for record in data["imports"] if not record["symbol_mismatch"]]
                self.assertEqual((resolved["providers"], resolved["references"]), (["leaf.prx"], 1))
        import_audit.needed_registry_path(game).write_text('["leaf.prx"]')
        alternate = work.libs / ".." / game.name
        code, _, err = work.run(alternate, "--json", str(report), registries=[plugin, sibling])
        self.assertEqual((code, err), (0, ""))
        data = json.loads(report.read_text())
        self.assertEqual(data["registries"], [str(alternate), str(plugin), str(sibling)])
        record, = data["imports"]
        self.assertEqual((record["providers"], record["references"]), (["leaf.prx"], 3))

    def test_linux_plugin_can_reach_a_host_through_a_guest_dependency(self):
        work = self.work
        game, report = work.root / "game.registry.json", work.root / "audit.json"
        plugin = work.root / "game.plugin.prx.guest.prx.registry.json"
        child = work.root / "game.child.prx.guest.prx.registry.json"
        (work.libs / "leaf.prx").write_bytes(exporting("shared"))
        (work.modules / "Game.prx").write_bytes(exporting(nid_names.compute_nid("shared")))
        (work.modules / "child.prx").write_bytes(build_identified_module([], ["leaf.prx"], declared=["Child"]))
        write_registry(game, [("shared", "Game.prx")])
        write_registry(plugin, [("shared", "Game.prx")])
        write_registry(child, [])
        import_audit.needed_registry_path(plugin).write_text("[]")
        import_audit.needed_registry_path(child).write_text('["leaf.prx"]')
        for filename, needed in (("plugin.prx", []), ("plugin.prx", ["Child.prx"]),
                                 ("plugin.prx.guest.prx", []), ("plugin.prx.guest.prx", ["$ORIGIN/child.prx.guest.prx"])):
            with self.subTest(filename=filename, needed=needed):
                (work.modules / filename).write_bytes(build_sectionless_elf([], needed))
                code, _, err = work.run(game, "--json", str(report), registries=[child, plugin])
                self.assertEqual((code, err), (1, ""))
                data = json.loads(report.read_text())
                self.assertEqual([stop["nid"] for stop in data["stops"]], ["shared", None, None if needed else "shared"])
                self.assertEqual(data["references"], 2)

    def test_linux_guest_literal_ignores_hosts_needed_only_by_a_deferred_module(self):
        work = self.work
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        plugin = work.root / "game.plugin.prx.guest.prx.registry.json"
        write_registry(plugin, [])
        (work.root / "game.plugin.prx.guest.prx.needed.json").write_text('["leaf.prx"]')
        (work.libs / "leaf.prx").write_bytes(exporting("shared"))
        (work.modules / "Game.prx").write_bytes(exporting(nid_names.compute_nid("shared")))
        for startup, weak in ((False, False), (False, True), (True, False)):
            with self.subTest(startup=startup, weak=weak):
                (work.root / "game.needed.json").write_text('["leaf.prx"]' if startup else '[]')
                write_registry(registry, [("shared", "Game.prx", weak)])
                code, _, err = work.run(registry, "--json", str(report), registries=[plugin])
                self.assertEqual((code, err), (int(not startup), ""))
                data = json.loads(report.read_text())
                self.assertEqual(data["stops"][0]["nid"], None if startup or weak else "shared")
                self.assertEqual(data["needed_libraries"], ["leaf.prx"])

    def test_qualified_windows_guest_import_requires_the_literal_export(self):
        work = self.work
        name, library = "strlen", "example.prx"
        nid = nid_names.compute_nid(name)
        guest = library + ".guest.prx"
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        (work.libs / "other.prx").write_bytes(build_pe([]))
        for symbol, owner, names, weak, mismatch in (
                (name, library, [nid], False, True),
                (name, library.upper(), [nid], True, True),
                (name, library, [name, nid], False, False),
                (nid, library, [nid], False, False),
                (name, "", [nid], False, False)):
            with self.subTest(symbol=symbol, owner=owner, exports=names, weak=weak):
                (work.modules / guest).write_bytes(build_pe(sorted(names)))
                write_registry(registry, [(symbol, owner, weak)])
                code, _, err = work.run(registry, "--json", str(report))
                self.assertEqual((code, err), (int(mismatch), ""))
                data = json.loads(report.read_text())
                record, = data["imports"]
                self.assertEqual(record["class"], "module" if owner else "implemented")
                self.assertEqual(record["providers"], [guest])
                self.assertIs(record["symbol_mismatch"], mismatch)
                self.assertEqual(data["symbol_mismatch"], int(mismatch))
                self.assertEqual(data["stops"][0]["nid"], symbol if mismatch and not weak else None)

    def test_host_libc_literal_precedes_a_guest_nid_only_export(self):
        work = self.work
        name, library = "strlen", "libc.prx"
        (work.libs / library).write_bytes(build_pe([name]))
        (work.libs / "libkernel.prx").write_bytes(build_pe([]))
        (work.modules / "libc.prx.guest.prx").write_bytes(build_pe([nid_names.compute_nid(name)]))
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [(name, library)])
        (work.root / "game.needed.json").write_text(json.dumps(["libkernel.prx"]))
        code, _, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (0, ""))
        record, = json.loads(report.read_text())["imports"]
        self.assertEqual((record["providers"], record["symbol_mismatch"]), ([library], False))

    def test_windows_guest_name_mismatch_requires_only_pe_providers(self):
        work = self.work
        nid = nid_names.compute_nid("strlen")
        elf, pe = "example.prx.guest.prx", "example.sprx.guest.prx"
        (work.libs / "other.prx").write_bytes(build_pe([]))
        (work.modules / elf).write_bytes(exporting(nid))
        (work.modules / pe).write_bytes(build_pe([nid]))
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        for owner, providers, mismatch in (("example.prx", [elf], False), ("example.suprx", [elf, pe], False), ("example.sprx", [pe], True)):
            with self.subTest(owner=owner):
                write_registry(registry, [("strlen", owner)])
                code, _, err = work.run(registry, "--json", str(report))
                self.assertEqual((code, err), (int(mismatch), ""))
                record, = json.loads(report.read_text())["imports"]
                self.assertEqual(record["providers"], providers)
                self.assertIs(record["symbol_mismatch"], mismatch)

    def test_named_guest_provider_requires_matching_export(self):
        work = self.work
        library, nid = "libSceSynthetic.prx", "AAAAAAAAAAA"
        (work.libs / library).write_bytes(exporting(nid))
        write_source(work.source, "libSceSynthetic",
                     'APS5_EXPORT("AAAAAAAAAAA", sceSynthetic);\n' + STUB_SOURCE.format(name="sceSynthetic"))
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        (work.modules / library).write_bytes(exporting("BBBBBBBBBBB"))
        (work.modules / "other.prx").write_bytes(exporting(nid))
        write_registry(registry, [(nid, library)])
        code, _, err = work.run(registry, "--json", str(report), "--strict-stubs")
        self.assertEqual((code, err), (1, ""))
        data = json.loads(report.read_text())
        self.assertEqual(data["imports"][0]["class"], "absent")
        self.assertEqual(data["imports"][0]["providers"], [])
        self.assertEqual(data["stops"][0]["nid"], nid)
        self.assertEqual(data["references"], 1)

    def test_bundled_libc_falls_back_to_the_host_libc_the_relinker_appends(self):
        nid, other, library = "AAAAAAAAAAA", "BBBBBBBBBBB", "libc.prx"
        internal = ["libkernel.prx", "libc.prx", "libSceLibcInternal.prx"]
        cases = (({other: [library]}, {nid: [library]}, {}, internal, "implemented", [library]),
                 ({other: [library]}, {nid: [library]}, {(library, nid): "stdio"}, internal, "stub", [library]),
                 ({other: [library]}, {nid: [library]}, {}, ["libkernel.prx", "libc.prx"], "absent", []),
                 ({other: [library]}, {nid: ["libSceOther.prx"]}, {}, internal, "absent", []),
                 ({nid: [library]}, {nid: [library]}, {(library, nid): "stdio"}, internal, "module", [library]))
        for guest_exports, host_exports, stubs, needed, expected, providers in cases:
            for imported in (library, "libc.sprx"):
                with self.subTest(guest=guest_exports, hosts=host_exports, stubs=stubs, needed=needed, library=imported):
                    records, _ = import_audit.audit(
                        [(nid, imported, False)], host_exports, stubs, {library, "libSceOther.prx", "libSceLibcInternal.prx"},
                        import_audit.ModuleNames({library}), {}, guest_exports, needed_libraries=needed)
                    self.assertEqual(records[0]["class"], expected)
                    self.assertEqual(records[0]["providers"], providers)
        records, _ = import_audit.audit(
            [(nid, "libSceSynthetic.prx", False)], {nid: ["libSceSynthetic.prx"]}, {}, {"libSceSynthetic.prx"},
            import_audit.ModuleNames({"libSceSynthetic.prx"}), {}, {other: ["libSceSynthetic.prx"]},
            needed_libraries=["libSceLibcInternal.prx", "libSceSynthetic.prx"])
        self.assertEqual(records[0]["class"], "absent")

    def windows_libc_import(self, dependency, symbol, exports, *, library="libc.prx", host="libc.prx", guest=(), stub=None):
        work = Workspace()
        self.addCleanup(work.close)
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [(symbol, library)])
        import_audit.needed_registry_path(registry).write_text(json.dumps([dependency]), encoding="utf-8")
        (work.modules / (library + ".guest.prx")).write_bytes(build_pe(guest))
        (work.libs / Path(dependency).with_suffix(".prx")).write_bytes(build_pe([]))
        (work.libs / host).write_bytes(build_pe(exports))
        if stub:
            write_source(work.source, "libc", STUB_SOURCE.format(name=stub))
        code, _, err = work.run(registry, "--strict-stubs", "--json", str(report))
        self.assertEqual(err, "")
        data = json.loads(report.read_text(encoding="utf-8"))
        record, = data["imports"]
        return code, record, data["stops"][0]["nid"]

    def test_windows_kernel_dependency_keeps_host_libc_after_bundled_libc(self):
        nid = "AAAAAAAAAAA"
        for dependency, host in (("libkernel.prx", "libc.prx"), ("libkernel_sys.sprx", "libc.prx"),
                                 ("libkernel_web.suprx", "libc.prx"), ("libkernel.debug_prx", "LibC.prx")):
            with self.subTest(dependency=dependency, host=host):
                code, record, stop = self.windows_libc_import(dependency, nid, [nid], host=host)
                self.assertEqual((code, record["class"], record["providers"], stop), (0, "implemented", [host], None))

    def test_windows_bundled_libc_requires_a_matching_host_search(self):
        nid = "AAAAAAAAAAA"
        for dependency, library in (("libSceOther.prx", "libc.prx"), ("libkernel.prx", "LibC.prx"),
                                    ("libSceLibcInternal.prx", "LibC.prx")):
            with self.subTest(dependency=dependency, library=library):
                code, record, stop = self.windows_libc_import(dependency, nid, [nid], library=library)
                self.assertEqual((code, record["class"], record["providers"], stop), (1, "absent", [], nid))

    def test_windows_bundled_libc_precedes_host_stub(self):
        name = "sceSynthetic"
        nid = nid_names.compute_nid(name)
        for host in ("libc.prx", "LibC.prx"):
            for guest, expected in (([], (1, "stub", [host], name)), ([nid], (0, "module", ["libc.prx.guest.prx"], None))):
                with self.subTest(host=host, guest=guest):
                    code, record, stop = self.windows_libc_import("libkernel.prx", nid, [nid], host=host, guest=guest, stub=name)
                    self.assertEqual((code, record["class"], record["providers"], record["name"]), expected)
                    self.assertIsNone(stop)

    def test_windows_bundled_libc_host_nid_does_not_resolve_literal_name(self):
        for dependency in ("libkernel.prx", "libSceLibcInternal.prx"):
            with self.subTest(dependency=dependency):
                code, record, stop = self.windows_libc_import(dependency, "strlen", [nid_names.compute_nid("strlen")])
                self.assertEqual((code, record["class"], record["providers"], stop), (1, "implemented", ["libc.prx"], "strlen"))
                self.assertTrue(record["symbol_mismatch"])

    def test_bundled_libc_internal_keeps_the_host_libc_out(self):
        nid, other = "AAAAAAAAAAA", "BBBBBBBBBBB"
        needed = ["libkernel.prx", "libc.prx", "libSceLibcInternal.prx"]
        for internal in ("libSceLibcInternal.prx", "libSceLibcInternal.sprx"):
            with self.subTest(internal=internal):
                records, _ = import_audit.audit(
                    [(nid, "libc.prx", False)], {nid: ["libc.prx"]}, {}, {"libc.prx", "libSceLibcInternal.prx"},
                    import_audit.ModuleNames({"libc.prx", internal}), {}, {other: ["libc.prx"]}, needed_libraries=needed)
                self.assertEqual(records[0]["class"], "absent")
                self.assertEqual(records[0]["providers"], [])

    def test_windows_internal_libc_guest_fallback(self):
        work = self.work
        internal, libc, guest = "libSceLibcInternal.prx", "libc.prx", "LibC.prx.guest.prx"
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        entry = {"nid": "shared#A#B", "library": internal, "guestLibcFallback": guest}
        legacy = {"nid": "shared#A#B", "library": internal}
        (work.modules / guest).write_bytes(build_pe(["shared"]))
        (work.libs / internal).write_bytes(build_pe([]))
        (work.libs / libc).write_bytes(build_pe([]))
        registry.write_text(json.dumps([entry]))
        code, _, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (1, ""))
        import_audit.needed_registry_path(registry).write_text(json.dumps([internal, libc]))
        for entries, expected in (([entry], [guest]), ([legacy], []),
                                  ([dict(entry, guestLibcFallback="other.prx.guest.prx")], [])):
            with self.subTest(entries=entries):
                registry.write_text(json.dumps(entries))
                code, _, err = work.run(registry, "--json", str(report))
                self.assertEqual((code, err), (0 if expected else 1, ""))
                data = json.loads(report.read_text())
                record, = data["imports"]
                self.assertEqual(record["providers"], expected)
                self.assertEqual(record["class"], "module" if expected else "absent")
                self.assertEqual(data["stops"][0]["nid"], None if expected else "shared")

        registry.write_text(json.dumps([entry]))
        other = work.root / "other.registry.json"
        other.write_text(json.dumps([legacy]))
        for first, second in ((registry, other), (other, registry)):
            code, _, err = work.run(first, "--json", str(report), registries=[second])
            self.assertEqual((code, err), (1, ""))
            data = json.loads(report.read_text())
            self.assertEqual({Path(stop["registry"]): stop["nid"] for stop in data["stops"]}, {registry: None, other: "shared"})

        for host in (internal, libc):
            with self.subTest(host=host):
                (work.libs / host).write_bytes(build_pe(["shared"]))
                code, _, err = work.run(registry, "--json", str(report))
                self.assertEqual((code, err), (0, ""))
                record, = json.loads(report.read_text())["imports"]
                self.assertEqual((record["class"], record["providers"]), ("implemented", [host]))
                (work.libs / host).write_bytes(build_pe([]))

        (work.libs / libc).write_bytes(exporting())
        code, _, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (1, ""))
        (work.libs / libc).write_bytes(build_pe([]))
        for export in ("other", "shared#suffix", nid_names.compute_nid("shared")):
            with self.subTest(export=export):
                (work.modules / guest).write_bytes(build_pe([export]))
                code, _, err = work.run(registry, "--json", str(report))
                self.assertEqual((code, err), (1, ""))
                self.assertEqual(json.loads(report.read_text())["stops"][0]["nid"], "shared")

        (work.modules / guest).write_bytes(build_pe([]))
        code, _, err = work.run(registry, "--json", str(report), registries=[other])
        self.assertEqual((code, err), (1, ""))
        stops = json.loads(report.read_text())["stops"]
        self.assertEqual([(stop["registry"], stop["nid"]) for stop in stops],
                         [(str(registry), "shared"), (str(other), "shared")])
        self.assertEqual(stops[0]["guest_libc_fallback"], guest)
        self.assertNotIn("guest_libc_fallback", stops[1])

        nid = nid_names.compute_nid("shared")
        (work.modules / guest).write_bytes(build_pe([nid]))
        registry.write_text(json.dumps([dict(entry, nid=nid + "#A#B")]))
        code, _, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (0, ""))
        self.assertEqual(json.loads(report.read_text())["imports"][0]["providers"], [guest])

    def test_registry_rejects_invalid_guest_libc_fallback(self):
        registry = self.work.root / "game.registry.json"
        for value in (None, 42, ".guest.prx", "libc.prx", "C:x.guest.prx", "a\0.guest.prx", "../libc.prx.guest.prx", r"dir\libc.prx.guest.prx"):
            with self.subTest(value=value), self.assertRaisesRegex(import_audit.AuditError, "guestLibcFallback"):
                registry.write_text(json.dumps([{"nid": "shared", "library": "libSceLibcInternal.prx", "guestLibcFallback": value}]))
                import_audit.read_registry(registry)

    def test_exact_guest_dependency_precedes_suffix_export(self):
        work = self.work
        name, nid = "sceSynthetic", nid_names.compute_nid("sceSynthetic")
        library, dependency = "libSceSynthetic.prx", "libSceSynthetic.sprx"
        (work.libs / library).write_bytes(exporting(nid))
        (work.modules / library).write_bytes(exporting(nid))
        write_source(work.source, "libSceSynthetic", STUB_SOURCE.format(name=name))
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [(nid, ""), (name, "", True)])
        import_audit.needed_registry_path(registry).write_text(json.dumps([dependency]))
        (work.modules / "consumer.prx").write_bytes(build_elf(
            [(nid, 0, GLOBAL_FUNCTION), (name, 0, 0x22)], [dependency]))
        for exports, expected, code in ((("BBBBBBBBBBB",), "stub", 1), ((nid,), "implemented", 0)):
            with self.subTest(exports=exports):
                (work.modules / dependency).write_bytes(exporting(*exports))
                result = subprocess.run(
                    [sys.executable, str(Path(import_audit.__file__)), str(registry),
                     "--libs", str(work.libs), "--modules", str(work.modules),
                     "--source", str(work.source), "--strict-stubs", "--json", str(report)],
                    capture_output=True, text=True, timeout=20)
                self.assertEqual((result.returncode, result.stderr), (code, ""), result.stdout)
                data = json.loads(report.read_text())
                self.assertEqual(data["references"], 4)
                self.assertEqual(data["references_by_class"][expected], 4)
                self.assertEqual(data["missing_libraries"], {})
                records = {(record["nid"], record.get("module")): record for record in data["imports"]}
                for importer in (None, "consumer.prx"):
                    self.assertFalse(records[(nid, importer)]["weak"])
                    self.assertTrue(records[(name, importer)]["weak"])
                    self.assertEqual(records[(nid, importer)]["providers"],
                                     [library] if expected == "stub" else [library, dependency])

    def test_named_exact_guest_precedes_suffix_export(self):
        work = self.work
        name, nid = "sceSynthetic", nid_names.compute_nid("sceSynthetic")
        library = "libSceSynthetic.prx"
        (work.libs / library).write_bytes(exporting(nid))
        write_source(work.source, "libSceSynthetic", STUB_SOURCE.format(name=name))
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        for exact, other in ((library, "libSceSynthetic.sprx"), ("libSceSynthetic.sprx", library)):
            with self.subTest(exact=exact):
                (work.modules / exact).write_bytes(exporting("BBBBBBBBBBB"))
                (work.modules / other).write_bytes(exporting(nid))
                write_registry(registry, [(nid, exact), (name, exact, True)])
                code, _, err = work.run(registry, "--strict-stubs", "--json", str(report))
                self.assertEqual((code, err), (1, ""))
                data = json.loads(report.read_text())
                self.assertEqual(data["references"], 2)
                self.assertEqual(data["references_by_class"]["absent"], 2)
                self.assertEqual(data["missing_libraries"], {})
                self.assertEqual(data["stops"][0]["nid"], nid)
                self.assertTrue(all(record["providers"] == [] for record in data["imports"]))

    def test_module_import_bindings_survive_the_audit(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting())
        registry, result = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [])
        symbols = [("optional", 0, 0x22), ("required", 0, GLOBAL_FUNCTION),
                   ("mixed#first", 0, 0x22), ("mixed#second", 0, GLOBAL_FUNCTION)]
        images = [build_elf(symbols), build_sectionless_elf(symbols),
                  build_sectionless_elf(symbols, gnu_hash=True)]
        for index, image in enumerate(images):
            with self.subTest(image=index):
                (work.modules / "guest.so").write_bytes(image)
                code, out, err = work.run(registry, "--json", str(result))
                self.assertEqual((code, err), (1, ""))
                data = json.loads(result.read_text())
                records = {record["nid"]: record for record in data["imports"]}
                self.assertTrue(records["optional"]["weak"])
                self.assertFalse(records["required"]["weak"])
                self.assertFalse(records["mixed"]["weak"])
                self.assertEqual(data["references"], 3)
                self.assertIn("optional  (weak import)", out)

    def test_converted_elf_tls_loader_is_not_a_missing_guest_library(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [])
        module = work.modules / "consumer.prx.guest.prx"
        for builder in (build_elf, build_sectionless_elf):
            with self.subTest(format=builder.__name__):
                module.write_bytes(builder([("AAAAAAAAAAA", 0, GLOBAL_FUNCTION)],
                                          ["libSceA.prx", "ld-linux-x86-64.so.2"]))
                code, _, err = work.run(registry, "--json", str(result))
                self.assertEqual((code, err), (0, ""))
                data = json.loads(result.read_text())
                self.assertEqual(data["missing_libraries"], {})
                self.assertEqual(data["references"], 1)
                self.assertEqual(data["unique_by_class"]["implemented"], 1)

    def test_tls_loader_exemption_preserves_other_needed_libraries(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting())
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [])
        for filename, needed in (("consumer.prx", "ld-linux-x86-64.so.2"),
                                 ("consumer.prx.guest.prx", "$ORIGIN/ld-linux-x86-64.so.2"),
                                 ("consumer.prx.guest.prx", "LD-LINUX-X86-64.SO.2"),
                                 ("consumer.prx.guest.prx", "libMissing.so.1")):
            with self.subTest(filename=filename, needed=needed):
                module = work.modules / filename
                module.write_bytes(build_elf([], [needed]))
                code, _, err = work.run(registry, "--json", str(result))
                self.assertEqual((code, err), (1, ""))
                self.assertEqual(json.loads(result.read_text())["missing_libraries"], {needed: 0})
                module.unlink()
        import_audit.needed_registry_path(registry).write_text(json.dumps(["ld-linux-x86-64.so.2"]))
        code, _, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        self.assertEqual(json.loads(result.read_text())["missing_libraries"], {"ld-linux-x86-64.so.2": 0})

    def test_module_sidecars_do_not_change_the_audit(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        (work.modules / "provider.prx").write_bytes(exporting("BBBBBBBBBBB"))
        (work.modules / "consumer.prx").write_bytes(build_elf([
            ("AAAAAAAAAAA", 0, GLOBAL_FUNCTION), ("BBBBBBBBBBB", 0, GLOBAL_FUNCTION)],
            ["libSceA.prx", "provider.prx"]))
        registry, result = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [("BBBBBBBBBBB", "provider.prx")])
        code, before_out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (0, ""))
        before = json.loads(result.read_text())
        for name, data in (("README", b"module notes\n"), ("notes.txt", b"EEEEEEEEEEE\n"),
                           ("provider.registry.json", b'[{"nid":"EEEEEEEEEEE","library":"missing.prx"}]'),
                           (".DS_Store", b"\x00\xffmetadata"), ("empty.txt", b"")):
            (work.modules / name).write_bytes(data)
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (0, ""))
        self.assertEqual(out, before_out)
        self.assertEqual(json.loads(result.read_text()), before)
        write_registry(registry, [("EEEEEEEEEEE", "notes.txt")])
        code, _, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(result.read_text())
        record = next(record for record in data["imports"] if record["nid"] == "EEEEEEEEEEE")
        self.assertEqual((record["class"], record["providers"]), ("absent", []))
        self.assertEqual(data["missing_libraries"], {"notes.txt": 1})

    def test_elf_modules_are_audited_regardless_of_filename(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        (work.modules / "provider.data").write_bytes(build_elf([
            ("AAAAAAAAAAA", 0, GLOBAL_FUNCTION), ("BBBBBBBBBBB", 1, GLOBAL_FUNCTION)], ["libSceA.prx"]))
        (work.modules / "consumer.prx").write_bytes(build_elf([
            ("BBBBBBBBBBB", 0, GLOBAL_FUNCTION)], ["provider.data"]))
        registry, result = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [("BBBBBBBBBBB", "provider.data")])
        code, _, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (0, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["references"], 3)
        self.assertEqual(data["unique_by_class"], {"implemented": 2, "partial": 0, "stub": 0, "absent": 0, "module": 1})
        self.assertEqual(data["missing_libraries"], {})
        records = {(record["nid"], record.get("module")): record for record in data["imports"]}
        self.assertEqual(records[("AAAAAAAAAAA", "provider.data")]["providers"], ["libSceA.prx"])
        self.assertEqual(records[("BBBBBBBBBBB", "consumer.prx")]["providers"], ["provider.data"])

    def test_module_matches_imports_that_name_another_module_suffix(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting())
        (work.modules / "shipping.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry, result = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [("AAAAAAAAAAA", "shipping.debug_prx")])
        code, _, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (0, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["missing_libraries"], {})
        record = next(record for record in data["imports"] if record["library"] == "shipping.debug_prx")
        self.assertEqual(record["class"], "module")

    def test_module_suffix_aliases_require_suffixes_on_both_filenames(self):
        work = self.work
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        cases = (("shipping.prx", "shipping"), ("shipping", "shipping.prx"),
                 ("shipping.data", "shipping.data.prx"), (".prx", ".sprx"))
        for windows in (False, True):
            (work.libs / "libc.prx").write_bytes(build_pe([]) if windows else exporting())
            for filename, alias in cases:
                module = work.modules / filename
                module.write_bytes(exporting("AAAAAAAAAAA"))
                try:
                    for needed in (filename, alias):
                        with self.subTest(windows=windows, filename=filename, needed=needed):
                            write_registry(registry, [("AAAAAAAAAAA", needed)])
                            import_audit.needed_registry_path(registry).write_text(json.dumps([needed]), encoding="utf-8")
                            code, _, err = work.run(registry, "--json", str(report))
                            exact = needed == filename
                            self.assertEqual((code, err), (0 if exact else 1, ""))
                            data = json.loads(report.read_text(encoding="utf-8"))
                            self.assertEqual(data["missing_libraries"], {} if exact else {needed: 1})
                            self.assertEqual(data["imports"][0]["class"], "module" if exact else "absent")
                            self.assertEqual(data["references"], 1)
                finally:
                    module.unlink()

    def test_module_names_ignore_case_for_windows_output_only(self):
        imports = [("AAAAAAAAAAA", "SDK-Shipping.debug_prx", False)]
        exports = {"AAAAAAAAAAA": ["sdk-shipping.prx"]}
        records, missing = import_audit.audit(imports, {}, {}, set(), import_audit.ModuleNames({"sdk-shipping.prx"}, fold=True),
                                             module_exports=exports)
        self.assertEqual((records[0]["class"], missing), ("module", {}))
        records, missing = import_audit.audit(imports, {}, {}, set(), import_audit.ModuleNames({"sdk-shipping.prx"}),
                                             module_exports=exports)
        self.assertEqual((records[0]["class"], missing), ("absent", {"SDK-Shipping.debug_prx": 1}))

    def test_windows_module_suffix_case_does_not_report_existing_modules_as_missing(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(build_pe([]))
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        cases = (("sdk-shipping.prx", "SDK-Shipping.DEBUG_PRX"),
                 ("SDK-SHIPPING.PRX", "sdk-shipping.sprx"),
                 ("Sdk-Shipping.SuPrX", "SDK-SHIPPING.debug_prx"),
                 ("SDK-SHIPPING.DEBUG_PRX", "sdk-shipping.PRX"))
        for filename, needed in cases:
            with self.subTest(filename=filename, needed=needed):
                module = work.modules / filename
                module.write_bytes(exporting("AAAAAAAAAAA"))
                try:
                    write_registry(registry, [("AAAAAAAAAAA", needed)])
                    import_audit.needed_registry_path(registry).write_text(json.dumps([needed]), encoding="utf-8")
                    code, _, err = work.run(registry, "--json", str(report), "--strict-providers")
                    self.assertEqual((code, err), (0, ""))
                    data = json.loads(report.read_text(encoding="utf-8"))
                    self.assertEqual(data["missing_libraries"], {})
                    self.assertEqual(data["unique_by_class"], {"implemented": 0, "partial": 0, "stub": 0, "absent": 0, "module": 1})
                    self.assertEqual(data["references"], 1)
                    self.assertEqual(data["imports"][0]["library"], needed)
                finally:
                    module.unlink()

    def test_elf_module_suffix_case_stays_significant(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting())
        (work.modules / "sdk-shipping.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        for suffix in ("PRX", "SPRX", "SUPRX", "DEBUG_PRX"):
            needed = "sdk-shipping." + suffix
            with self.subTest(needed=needed):
                write_registry(registry, [("AAAAAAAAAAA", needed)])
                code, _, err = work.run(registry, "--json", str(report))
                self.assertEqual((code, err), (1, ""))
                data = json.loads(report.read_text(encoding="utf-8"))
                self.assertEqual(data["missing_libraries"], {needed: 1})
                self.assertEqual(data["unique_by_class"], {"implemented": 0, "partial": 0, "stub": 0, "absent": 1, "module": 0})

    def test_converted_module_matches_imports_of_its_base_name(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting())
        (work.modules / "libSceFace.prx.guest.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry, result = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceFace.prx")])
        code, _, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (0, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["missing_libraries"], {})
        record = next(record for record in data["imports"] if record["library"] == "libSceFace.prx")
        self.assertEqual(record["class"], "module")

    def audit_library(self, library, *, nid="AAAAAAAAAAA"):
        work = self.work
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [(nid, library)])
        code, out, err = work.run(registry, "--json", str(report))
        self.assertEqual(err, "")
        data = json.loads(report.read_text(encoding="utf-8"))
        record, = (record for record in data["imports"] if record["library"] == library)
        return code, record["class"], record["providers"], data["missing_libraries"]

    def test_module_identity_is_read_from_standard_and_sce_tables(self):
        symbols = [("AAAAAAAAAAA", 1, GLOBAL_FUNCTION), ("BBBBBBBBBBB", 0, GLOBAL_FUNCTION)]
        for build in (build_sectionless_elf, build_sce_module):
            for tag in (0x61000043, 0x6100000d):
                with self.subTest(build=build.__name__, tag=hex(tag)):
                    image = build_identified_module(symbols, ["libc.prx"], soname="libOriginal.prx", declared=("Core", "Other"),
                                                    build=build, tag=tag)
                    self.assertEqual(import_audit.elf_module_identity("module.prx", image), ("libOriginal.prx", ("Core", "Other")))
                    self.assertEqual(import_audit.elf_imports("module.prx", image), ({"BBBBBBBBBBB": False}, {"libc.prx"}))
                    self.assertEqual(import_audit.elf_exports("module.prx", image), {"AAAAAAAAAAA"})
            with self.subTest(build=build.__name__, identity="none"):
                self.assertEqual(import_audit.elf_module_identity("module.prx", build(symbols)), (None, ()))
                self.assertEqual(import_audit.elf_module_identity("module.prx", build_identified_module(symbols, declared=("Core",), build=build)),
                                 (None, ("Core",)))
                self.assertEqual(import_audit.elf_module_identity("module.prx", build_identified_module(symbols, soname="libOriginal.prx", build=build)),
                                 ("libOriginal.prx", ()))
        self.assertEqual(import_audit.elf_module_identity("module.prx", exporting("AAAAAAAAAAA")), (None, ()))
        image = bytearray(build_identified_module(symbols[:1], declared=("Core",)))
        dynamic = struct.unpack_from("<IIQQQQQQ", image, 120)
        position = next(position for position in range(dynamic[2], dynamic[2] + dynamic[5], 16)
                        if struct.unpack_from("<q", image, position)[0] == 0x61000043)
        struct.pack_into("<Q", image, position + 8, 0x0101 << 32 | 0x10000)
        self.assertEqual(import_audit.elf_module_identity("module.prx", image), (None, ()))
        (self.work.libs / "libc.prx").write_bytes(exporting())
        (self.work.modules / "module.prx").write_bytes(image)
        self.assertEqual(self.audit_library("module.prx"), (0, "module", ["module.prx"], {}))
        self.assertEqual(self.audit_library("Core.prx"), (1, "absent", [], {"Core.prx": 1}))

    def test_library_resolves_to_the_module_that_declares_its_name(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting("BBBBBBBBBBB"))
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [("AAAAAAAAAAA", "Gameassemblies.prx"), ("BBBBBBBBBBB", "Gameassemblies.prx")])
        symbols = [("AAAAAAAAAAA", 1, GLOBAL_FUNCTION), ("BBBBBBBBBBB", 1, GLOBAL_FUNCTION)]
        module = work.modules / "GameAssemblies.prx"
        for build in (build_sectionless_elf, build_sce_module):
            for tag in (0x61000043, 0x6100000d):
                with self.subTest(build=build.__name__, tag=hex(tag)):
                    module.write_bytes(build_identified_module(symbols, declared=("Gameassemblies",), build=build, tag=tag))
                    code, out, err = work.run(registry, "--json", str(report))
                    self.assertEqual((code, err), (0, ""))
                    data = json.loads(report.read_text(encoding="utf-8"))
                    self.assertEqual(data["missing_libraries"], {})
                    self.assertEqual(data["unique_by_class"], {"implemented": 0, "partial": 0, "stub": 0, "absent": 0, "module": 2})
                    self.assertEqual([record["providers"] for record in data["imports"]], [[module.name], [module.name]])
                    self.assertIsNone(data["stops"][0]["nid"])
                    self.assertNotIn("Gameassemblies.prx", out)
        module.write_bytes(build_sectionless_elf(symbols))
        code, out, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(report.read_text(encoding="utf-8"))
        self.assertEqual(data["missing_libraries"], {"Gameassemblies.prx": 2})
        self.assertEqual({record["nid"]: (record["class"], record["providers"]) for record in data["imports"]},
                         {"AAAAAAAAAAA": ("absent", []), "BBBBBBBBBBB": ("implemented", ["libc.prx"])})

    def test_declared_module_name_need_not_resemble_the_file_name(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting())
        (work.modules / "plugin.prx").write_bytes(build_identified_module(
            [("AAAAAAAAAAA", 1, GLOBAL_FUNCTION)], declared=("0123456789abcdef", "EngineCore")))
        for library in ("EngineCore.prx", "EngineCore.sprx", "EngineCore.suprx", "EngineCore.debug_prx", "EngineCore",
                        "0123456789abcdef.prx"):
            with self.subTest(library=library):
                self.assertEqual(self.audit_library(library), (0, "module", ["plugin.prx"], {}))

    def test_library_that_no_module_declares_stays_missing(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting())
        (work.modules / "plugin.prx").write_bytes(build_identified_module(
            [("AAAAAAAAAAA", 1, GLOBAL_FUNCTION)], declared=("EngineCore",)))
        for library in ("Unknown.prx", "enginecore.prx", "ENGINECORE.prx", "EngineCore.PRX", "EngineCore.elf", "Engine.prx",
                        "EngineCore.prx.prx"):
            with self.subTest(library=library):
                self.assertEqual(self.audit_library(library), (1, "absent", [], {library: 1}))

    def test_module_dependency_resolves_to_the_module_that_declares_its_name(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting("AAAAAAAAAAA"))
        (work.modules / "plugin.prx").write_bytes(build_identified_module(
            [("AAAAAAAAAAA", 1, GLOBAL_FUNCTION)], declared=("EngineCore",)))
        consumer = work.modules / "consumer.prx"
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [])
        for needed, resolved in (("EngineCore.prx", True), ("Enginecore.prx", False)):
            with self.subTest(needed=needed):
                consumer.write_bytes(build_elf([("AAAAAAAAAAA", 0, GLOBAL_FUNCTION)], [needed]))
                code, _, err = work.run(registry, "--json", str(report))
                self.assertEqual((code, err), (0 if resolved else 1, ""))
                data = json.loads(report.read_text(encoding="utf-8"))
                self.assertEqual(data["missing_libraries"], {} if resolved else {needed: 0})
                record, = data["imports"]
                self.assertEqual((record["module"], record["providers"]),
                                 ("consumer.prx", ["libc.prx", "plugin.prx"] if resolved else ["libc.prx"]))
        module_registry = work.root / "game.consumer.prx.guest.prx.registry.json"
        write_registry(module_registry, [("AAAAAAAAAAA", "EngineCore.prx")])
        consumer.write_bytes(build_elf([("AAAAAAAAAAA", 0, GLOBAL_FUNCTION)], ["EngineCore.prx"]))
        code, _, err = work.run(registry, "--json", str(report), registries=[module_registry])
        self.assertEqual((code, err), (0, ""))
        record, = json.loads(report.read_text(encoding="utf-8"))["imports"]
        self.assertEqual((record["library"], record["class"], record["providers"]), ("EngineCore.prx", "module", ["plugin.prx"]))

    def test_module_name_declared_by_two_modules_matches_neither(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting())
        (work.libs / "libSceFoo.prx").write_bytes(exporting("BBBBBBBBBBB"))
        image = build_identified_module([("AAAAAAAAAAA", 1, GLOBAL_FUNCTION), ("BBBBBBBBBBB", 1, GLOBAL_FUNCTION)],
                                        declared=("Shared", "libSceFoo"))
        for name in ("first.prx", "second.prx"):
            (work.modules / name).write_bytes(image)
        for library in ("Shared.prx", "Shared.sprx", "Shared"):
            with self.subTest(library=library):
                self.assertEqual(self.audit_library(library), (1, "absent", [], {library: 1}))
        self.assertEqual(self.audit_library("libSceFoo.prx", nid="BBBBBBBBBBB"), (0, "implemented", ["libSceFoo.prx"], {}))
        self.assertEqual(self.audit_library("first.prx"), (0, "module", ["first.prx"], {}))
        (work.modules / "Shared.prx").write_bytes(exporting("AAAAAAAAAAA"))
        self.assertEqual(self.audit_library("Shared.prx"), (0, "module", ["Shared.prx"], {}))
        self.assertEqual(self.audit_library("Shared.sprx"), (0, "module", ["Shared.prx"], {}))

    def test_backup_copy_does_not_make_a_module_identity_ambiguous(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting())
        symbols = [("AAAAAAAAAAA", 1, GLOBAL_FUNCTION)]
        cases = ((build_identified_module(symbols, declared=("Core",)), "Core.prx", (None, ("Core",))),
                 (build_identified_module(symbols, soname="libCore.prx", declared=("Core",)), "libCore.prx", ("libCore.prx", ("Core",))))
        for image, library, identity in cases:
            with self.subTest(library=library):
                for name in ("main.prx", "main.prx.bak", "main.prx.bak.old"):
                    (work.modules / name).write_bytes(image)
                self.assertEqual(import_audit.read_modules([work.modules])[3], {"main.prx": identity})
                self.assertEqual(self.audit_library(library), (0, "module", ["main.prx"], {}))
        (work.modules / "main.prx.bak").write_bytes(build_identified_module(symbols, declared=("Other",)))
        (work.modules / "main.prx.bak.old").unlink()
        self.assertEqual(import_audit.read_modules([work.modules])[3],
                         {"main.prx": ("libCore.prx", ("Core",)), "main.prx.bak": (None, ("Other",))})
        self.assertEqual(self.audit_library("Other.prx"), (0, "module", ["main.prx.bak"], {}))
        elsewhere = work.root / "elsewhere"
        elsewhere.mkdir()
        (elsewhere / "main.prx.copy").write_bytes(build_identified_module(symbols, soname="libCore.prx", declared=("Core",)))
        self.assertEqual(sorted(import_audit.read_modules([work.modules, elsewhere])[3]), ["main.prx", "main.prx.bak", "main.prx.copy"])

    def test_library_resolves_to_the_module_with_that_soname(self):
        work = self.work
        symbols = [("AAAAAAAAAAA", 1, GLOBAL_FUNCTION)]
        for windows in (False, True):
            (work.libs / "libc.prx").write_bytes(build_pe([]) if windows else exporting())
            for build in (build_sectionless_elf, build_sce_module):
                (work.modules / "renamed.prx").write_bytes(build_identified_module(symbols, soname="libOriginal.prx", build=build))
                with self.subTest(windows=windows, build=build.__name__):
                    self.assertEqual(self.audit_library("libOriginal.prx"), (0, "module", ["renamed.prx"], {}))
                    for library in ("libOriginal.sprx", "liboriginal.prx", "libOriginal"):
                        self.assertEqual(self.audit_library(library), (1, "absent", [], {library: 1}))

    def test_soname_of_two_modules_or_of_another_file_matches_neither(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting())
        first, second = [("AAAAAAAAAAA", 1, GLOBAL_FUNCTION)], [("BBBBBBBBBBB", 1, GLOBAL_FUNCTION)]
        cases = (("libfoo.prx", None, "libfoo_old.prx", "libfoo.prx", "libfoo.prx"),
                 ("libfoo.prx", "libfoo.prx", "libfoo_old.prx", "libfoo.prx", "libfoo.prx"),
                 ("physical.prx", None, "renamed.prx", "physical.prx", "physical.prx"),
                 ("first.prx", "libShared.prx", "second.prx", "libShared.prx", "libShared.prx"))
        for filename, soname, other, other_soname, library in cases:
            with self.subTest(filename=filename, soname=soname, other=other):
                (work.modules / filename).write_bytes(build_identified_module(first, soname=soname))
                (work.modules / other).write_bytes(build_identified_module(second, soname=other_soname))
                try:
                    matched = (0, "module", [filename], {}) if filename == library else (1, "absent", [], {library: 1})
                    self.assertEqual(self.audit_library(library), matched)
                    unmatched = (1, "absent", [], {} if filename == library else {library: 1})
                    self.assertEqual(self.audit_library(library, nid="BBBBBBBBBBB"), unmatched)
                finally:
                    (work.modules / filename).unlink()
                    (work.modules / other).unlink()

    def test_soname_of_two_modules_is_not_matched_by_a_declared_name(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting())
        symbols = [("AAAAAAAAAAA", 1, GLOBAL_FUNCTION)]
        (work.modules / "a.prx").write_bytes(build_identified_module(symbols, soname="libS.prx"))
        (work.modules / "b.prx").write_bytes(build_identified_module(symbols, soname="libS.prx"))
        (work.modules / "c.prx").write_bytes(build_identified_module(symbols, declared=("libS",)))
        modules = import_audit.ModuleNames({"a.prx", "b.prx", "c.prx"}, identities=import_audit.read_modules([work.modules])[3])
        self.assertNotIn("libS.prx", modules)
        self.assertEqual(self.audit_library("libS.prx"), (1, "absent", [], {"libS.prx": 1}))
        (work.modules / "b.prx").unlink()
        self.assertEqual(self.audit_library("libS.prx"), (0, "module", ["a.prx"], {}))

    def test_guest_libc_fallback_record_is_matched_by_file_name_only(self):
        work = self.work
        internal, libc, guest = "libSceLibcInternal.prx", "libc.prx", "LibC.prx.guest.prx"
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        registry.write_text(json.dumps([{"nid": "shared#A#B", "library": internal, "guestLibcFallback": guest}]))
        (work.modules / guest).write_bytes(build_pe(["shared"]))
        (work.libs / internal).write_bytes(build_pe([]))
        (work.libs / libc).write_bytes(build_pe([]))
        exported = [("shared", 1, GLOBAL_FUNCTION)]
        extras = (None, build_identified_module([], declared=("libSceLibcInternal",)),
                  build_identified_module(exported, declared=("libSceLibcInternal",)),
                  build_identified_module([], soname=internal))
        for companion, expected in (([internal, libc], (0, "module", [guest])), (None, (1, "absent", []))):
            if companion:
                import_audit.needed_registry_path(registry).write_text(json.dumps(companion))
            else:
                import_audit.needed_registry_path(registry).unlink()
            for index, extra in enumerate(extras):
                with self.subTest(companion=companion, extra=index):
                    if extra is None:
                        (work.modules / "extra.prx").unlink(missing_ok=True)
                    else:
                        (work.modules / "extra.prx").write_bytes(extra)
                    code, _, err = work.run(registry, "--json", str(report))
                    self.assertEqual(err, "")
                    record, = json.loads(report.read_text(encoding="utf-8"))["imports"]
                    self.assertEqual((code, record["class"], record["providers"]), expected)

    def test_identity_match_selects_the_providers_of_a_file_name_match(self):
        work = self.work
        symbols = [("AAAAAAAAAAA", 1, GLOBAL_FUNCTION)]
        module, converted = work.modules / "GameAssemblies.prx", work.modules / "GameAssemblies.prx.guest.prx"
        for windows in (False, True):
            (work.libs / "libc.prx").write_bytes(build_pe([]) if windows else exporting())
            converted.write_bytes(build_pe(["AAAAAAAAAAA"]) if windows else exporting("AAAAAAAAAAA"))
            for identity in ({"soname": "Gameassemblies.prx"}, {"declared": ("Gameassemblies",)}):
                module.write_bytes(build_identified_module(symbols, **identity))
                for library in (module.name, "Gameassemblies.prx"):
                    with self.subTest(windows=windows, identity=identity, library=library):
                        self.assertEqual(self.audit_library(library), (0, "module", [module.name, converted.name], {}))

    def test_windows_output_folds_file_names_and_not_declared_module_names(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(build_pe([]))
        symbols = [("AAAAAAAAAAA", 1, GLOBAL_FUNCTION)]
        module = work.modules / "GameAssemblies.prx"
        for declared in ((), ("Gameassemblies",)):
            module.write_bytes(build_identified_module(symbols, declared=declared))
            for library in ("Gameassemblies.prx", "GAMEASSEMBLIES.PRX", "gameassemblies.sprx"):
                with self.subTest(declared=declared, library=library):
                    self.assertEqual(self.audit_library(library), (0, "module", [module.name], {}))
            with self.subTest(declared=declared, library="Gameassemblies.elf"):
                self.assertEqual(self.audit_library("Gameassemblies.elf"), (1, "absent", [], {"Gameassemblies.elf": 1}))
        module.unlink()
        (work.modules / "plugin.prx").write_bytes(build_identified_module(symbols, declared=("EngineCore",)))
        self.assertEqual(self.audit_library("EngineCore.prx"), (0, "module", ["plugin.prx"], {}))
        for library in ("enginecore.prx", "ENGINECORE.PRX"):
            with self.subTest(library=library):
                self.assertEqual(self.audit_library(library), (1, "absent", [], {library: 1}))

    def test_module_name_precedence_follows_the_relinker(self):
        work = self.work
        first, second = [("AAAAAAAAAAA", 1, GLOBAL_FUNCTION)], [("BBBBBBBBBBB", 1, GLOBAL_FUNCTION)]
        physical, renamed = work.modules / "ENGINECORE.suprx", work.modules / "renamed.prx"
        for windows in (False, True):
            (work.libs / "libc.prx").write_bytes(build_pe([]) if windows else exporting())
            physical.write_bytes(build_identified_module(first, declared=("unrelated",)))
            renamed.write_bytes(build_identified_module(second, declared=("EngineCore",)))
            chosen, other = (physical.name, renamed.name) if windows else (renamed.name, physical.name)
            with self.subTest(windows=windows, precedence="file name before declared name"):
                for nid, provider in (("AAAAAAAAAAA", physical.name), ("BBBBBBBBBBB", renamed.name)):
                    expected = (0, "module", [chosen], {}) if provider == chosen else (1, "absent", [], {})
                    self.assertEqual(self.audit_library("EngineCore.suprx", nid=nid), expected)
            renamed.write_bytes(build_identified_module(second, soname="EngineCore.suprx", declared=("Other",)))
            with self.subTest(windows=windows, precedence="SONAME before folded file name"):
                self.assertEqual(self.audit_library("EngineCore.suprx", nid="BBBBBBBBBBB"), (0, "module", [renamed.name], {}))
                self.assertEqual(self.audit_library("EngineCore.suprx", nid="AAAAAAAAAAA"), (1, "absent", [], {}))
            physical.write_bytes(build_identified_module(first, declared=("EngineCore",)))
            with self.subTest(windows=windows, precedence="SONAME before declared name"):
                self.assertEqual(self.audit_library("EngineCore.suprx", nid="BBBBBBBBBBB"), (0, "module", [renamed.name], {}))
                self.assertEqual(self.audit_library("EngineCore.suprx", nid="AAAAAAAAAAA"), (1, "absent", [], {}))

    def test_module_names_without_identities_match_as_before(self):
        imports = [("AAAAAAAAAAA", "EngineCore.prx", False)]
        exports = {"AAAAAAAAAAA": ["plugin.prx"]}
        for fold in (False, True):
            with self.subTest(fold=fold):
                records, missing = import_audit.audit(imports, {}, {}, set(), import_audit.ModuleNames({"plugin.prx"}, fold=fold),
                                                     module_exports=exports)
                self.assertEqual((records[0]["class"], missing), ("absent", {"EngineCore.prx": 1}))
                modules = import_audit.ModuleNames({"plugin.prx"}, fold=fold, identities={"plugin.prx": (None, ("EngineCore",))})
                records, missing = import_audit.audit(imports, {}, {}, set(), modules, module_exports=exports)
                self.assertEqual((records[0]["class"], records[0]["providers"], missing), ("module", ["plugin.prx"], {}))
                self.assertEqual(sorted(modules), ["plugin.prx"])

    def test_windows_identity_match_checks_corresponding_pe_exports(self):
        work = self.work
        name = "strlen"
        nid = nid_names.compute_nid(name)
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [(name, "Alias.prx")])
        (work.libs / "libc.prx").write_bytes(build_pe([]))
        (work.libs / "Alias.prx").write_bytes(build_pe([name]))
        (work.modules / "Game.sprx.guest.prx").write_bytes(build_pe([name]))
        module, converted = work.modules / "Game.prx", work.modules / "game.prx.guest.prx"
        cases = (
            (None, 0, "module", False, [module.name]),
            ([nid], 1, "module", True, [module.name, converted.name]),
            ([name], 0, "module", False, [module.name, converted.name]),
            ([], 1, "absent", False, []),
        )
        for identity in ({"soname": "Alias.prx"}, {"declared": ("Alias",)}):
            module.write_bytes(build_identified_module(
                [(name, 1, GLOBAL_FUNCTION), (nid, 2, GLOBAL_FUNCTION)], **identity
            ))
            for pe_exports, status, kind, mismatch, providers in cases:
                with self.subTest(identity=identity, pe_exports=pe_exports):
                    if pe_exports is None:
                        converted.unlink(missing_ok=True)
                    else:
                        converted.write_bytes(build_pe(pe_exports))
                    code, out, err = work.run(registry, "--json", str(report))
                    self.assertEqual((code, err), (status, ""))
                    data = json.loads(report.read_text(encoding="utf-8"))
                    record, = data["imports"]
                    self.assertEqual((record["class"], record["symbol_mismatch"], record["providers"]),
                                     (kind, mismatch, providers))
                    self.assertEqual((data["stops"][0]["nid"], data["missing_libraries"]),
                                     (name if status else None, {}))
                    self.assertEqual("Qualified import names exported only as their NID" in out, mismatch)

    def test_windows_identity_does_not_infer_an_ambiguous_pe_pair(self):
        work = self.work
        name = "strlen"
        nid = nid_names.compute_nid(name)
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [(name, "Alias.prx")])
        (work.libs / "libc.prx").write_bytes(build_pe([]))
        module = work.modules / "Game.prx"
        module.write_bytes(build_identified_module([(nid, 1, GLOBAL_FUNCTION)], soname="Alias.prx"))
        first = work.modules / "Game.prx.guest.prx"
        other_modules = work.root / "other-modules"
        other_modules.mkdir()
        second = other_modules / "game.prx.guest.prx"
        for converted in (first, second):
            converted.write_bytes(build_pe([nid]))
        code, _, err = work.run(registry, "--modules", str(other_modules), "--json", str(report))
        self.assertEqual((code, err), (0, ""))
        record, = json.loads(report.read_text(encoding="utf-8"))["imports"]
        self.assertEqual((record["class"], record["symbol_mismatch"], record["providers"]),
                         ("module", False, [module.name, first.name, second.name]))

    def test_bad_named_modules_and_malformed_elf_are_not_ignored(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting())
        registry, result = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [])
        previous = b'{"previous":"report"}\n'
        invalid_class = bytearray(exporting())
        invalid_class[4] = 1
        candidates = [("guest" + suffix, b"module placeholder\n")
                      for suffix in (".prx", ".sprx", ".suprx", ".debug_prx", ".elf", ".PRX")]
        candidates += [("truncated.data", b"\x7fELF"), ("unsupported.data", invalid_class)]
        for name, image in candidates:
            module = work.modules / name
            module.write_bytes(image)
            for exists in (False, True):
                with self.subTest(name=name, existing_report=exists):
                    if exists:
                        result.write_bytes(previous)
                    else:
                        result.unlink(missing_ok=True)
                    code, out, err = work.run(registry, "--json", str(result))
                    self.assertEqual((code, out), (2, ""))
                    self.assertIn(name, err)
                    self.assertIn("ELF", err)
                    if exists:
                        self.assertEqual(result.read_bytes(), previous)
                    else:
                        self.assertFalse(result.exists())
            module.unlink()

    def test_pe_and_self_modules_are_not_ignored_as_sidecars(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting())
        registry, result = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [])
        previous = b'{"previous":"report"}\n'
        for image in (build_pe(["alpha"]), b"\x4f\x15\x3d\x1d" + bytes(64),
                      b"\x54\x14\xf5\xee" + bytes(64)):
            for name in ("guest.prx", "metadata.txt"):
                module = work.modules / name
                module.write_bytes(image)
                with self.subTest(name=name, magic=bytes(image[:4])):
                    result.write_bytes(previous)
                    code, out, err = work.run(registry, "--json", str(result))
                    self.assertEqual((code, out), (2, ""))
                    self.assertIn(name, err)
                    self.assertIn("ELF", err)
                    self.assertEqual(result.read_bytes(), previous)
                module.unlink()

    def test_module_needed_library_without_a_file_is_missing(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting())
        (work.modules / "main.prx").write_bytes(build_elf([], ["libSceMissing.prx"]))
        registry = work.root / "game.json"
        write_registry(registry, [])
        result = work.root / "audit.json"
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(result.read_text())
        self.assertEqual((data["references"], data["imports"]), (0, []))
        self.assertEqual(data["missing_libraries"], {"libSceMissing.prx": 0})
        self.assertIn("libSceMissing.prx: 0 imports", out)

    def test_module_dependency_is_not_counted_as_an_import(self):
        work = self.work
        note = "Libraries with 0 imports are declared dependencies"
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        work.root.joinpath("game.needed.json").write_text('["libSceA.prx", "Party.prx"]')
        modules, registries = ("first.prx", "second.prx"), []
        for name in modules:
            (work.modules / name).write_bytes(build_elf([("AAAAAAAAAAA", 0, GLOBAL_FUNCTION)], ["libSceA.prx", "Party.prx"]))
            registries.append(work.root / f"game.{name}.guest.prx.registry.json")
            write_registry(registries[-1], [("AAAAAAAAAAA", "libSceA.prx")])
        for passed in ([], registries):
            with self.subTest(registries=len(passed)):
                code, out, err = work.run(registry, "--json", str(result), registries=passed)
                self.assertEqual((code, err), (1, ""))
                self.assertEqual(json.loads(result.read_text())["missing_libraries"], {"Party.prx": 0})
                self.assertIn("Party.prx: 0 imports", out)
                self.assertIn(note, out)
        write_registry(registries[0], [("AAAAAAAAAAA", "libSceA.prx"), ("BBBBBBBBBBB", "Party.prx"), ("CCCCCCCCCCC", "Party.prx")])
        code, out, err = work.run(registry, "--json", str(result), registries=registries)
        self.assertEqual((code, err), (1, ""))
        self.assertEqual(json.loads(result.read_text())["missing_libraries"], {"Party.prx": 2})
        self.assertNotIn(note, out)

    def test_module_without_a_registry_keeps_the_library_its_absent_imports_may_need(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [])
        (work.modules / "first.prx").write_bytes(build_elf(
            [("BBBBBBBBBBB", 0, GLOBAL_FUNCTION), ("CCCCCCCCCCC", 0, GLOBAL_FUNCTION)], ["Party.prx"]))
        (work.modules / "second.prx").write_bytes(build_elf([], ["Party.prx"]))
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(result.read_text())
        self.assertEqual([record["class"] for record in data["imports"]], ["absent", "absent"])
        self.assertEqual(data["missing_libraries"], {"Party.prx": 1})
        self.assertNotIn("Libraries with 0 imports", out)

    def test_missing_library_is_located_next_to_the_registry(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting())
        (work.modules / "main.prx").write_bytes(build_elf([], ["libSceMissing.prx", "libSceGone.prx"]))
        registry = work.root / "game.json"
        write_registry(registry, [])
        elsewhere = work.root / "in" / "Media Modules"
        elsewhere.mkdir(parents=True)
        (elsewhere / "libSceMissing.prx").write_bytes(exporting("DDDDDDDDDDD"))
        code, out, err = work.run(registry)
        self.assertEqual((code, err), (1, ""))
        self.assertIn(f"libSceMissing.prx is in {elsewhere.resolve()}: pass that directory with --modules", out)
        self.assertNotIn("libSceGone.prx is in", out)
        code, out, err = work.run(registry, "--modules", str(elsewhere))
        self.assertNotIn("libSceMissing.prx is in", out)

    def test_missing_module_hints_follow_the_audit_name_rules(self):
        work = self.work
        registry = work.root / "game.registry.json"
        write_registry(registry, [])
        needed = ["plugin.prx", "audio.prx", "converted.prx", "$ORIGIN/../prx/scene.prx.guest.prx"]
        (work.root / "game.needed.json").write_text(json.dumps(needed), encoding="utf-8")
        elsewhere = work.root / "extra"
        elsewhere.mkdir()
        for filename in ("Plugin.prx", "audio.sprx", "converted.prx.guest.prx", "scene.prx.guest.prx"):
            (elsewhere / filename).write_bytes(exporting())
        for windows in (False, True):
            with self.subTest(windows=windows):
                (work.libs / "libc.prx").write_bytes(build_pe([]) if windows else exporting())
                code, out, err = work.run(registry)
                self.assertEqual((code, err), (1, ""))
                for library in needed[1:]:
                    self.assertIn(f"{library} is in {elsewhere.resolve()}: pass that directory with --modules", out)
                self.assertEqual("plugin.prx is in" in out, windows)
                code, out, err = work.run(registry, "--modules", str(elsewhere))
                self.assertEqual((code, err), (0 if windows else 1, ""))
                self.assertNotIn("pass that directory with --modules", out)

    def test_locate_search_root_rejects_registry_symlink_loop(self):
        loop = self.work.root / "loop.json"
        try:
            loop.symlink_to(loop.name)
        except (OSError, NotImplementedError):
            self.skipTest("symbolic links are unavailable")
        with self.assertRaises(import_audit.AuditError) as context:
            import_audit.locate_search_root(loop)
        self.assertIn("symbolic link loop", str(context.exception))

    def test_converted_module_resolves_plain_and_origin_library_names(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting())
        (work.modules / "libSceFace.prx.guest.prx").write_bytes(exporting("AAAAAAAAAAA"))
        (work.modules / "libc.prx.guest.prx").write_bytes(exporting("BBBBBBBBBBB"))
        (work.modules / "main.prx").write_bytes(build_elf([], [
            "$ORIGIN/libSceFace.prx.guest.prx",
            "$ORIGIN/../../sce_module/libc.prx.guest.prx",
            "$ORIGIN/../Plugins/libSceFace.prx.guest.prx",
        ]))
        registry = work.root / "game.registry.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceFace.prx")])
        (work.root / "game.needed.json").write_text('["libSceFace.prx"]')
        result = work.root / "audit.json"
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (0, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["missing_libraries"], {})
        self.assertEqual(data["unique_by_class"]["module"], 1)
        record = next(record for record in data["imports"] if record["nid"] == "AAAAAAAAAAA")
        self.assertEqual((record["class"], record["library"]), ("module", "libSceFace.prx"))
        self.assertNotIn("libSceFace.prx", out)

    def test_conflicting_module_files_preserve_or_leave_no_json_report(self):
        work = self.work
        first, second = work.modules, work.root / "other-modules"
        second.mkdir()
        (work.libs / "libc.prx").write_bytes(exporting())
        (first / "main.prx").write_bytes(build_elf([
            ("AAAAAAAAAAA", 0, GLOBAL_FUNCTION), ("BBBBBBBBBBB", 1, GLOBAL_FUNCTION)], ["libSceMissing.prx"]))
        registry, result = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [])
        code, _, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["unique_by_class"]["absent"], 1)
        self.assertEqual(data["missing_libraries"], {"libSceMissing.prx": 1})
        (second / "main.prx").write_bytes(exporting("CCCCCCCCCCC"))
        previous = b'{"previous": "complete report"}\n'
        for directories in ((first, second), (second, first)):
            for exists in (False, True):
                with self.subTest(directories=directories, existing_report=exists):
                    if exists:
                        result.write_bytes(previous)
                    else:
                        result.unlink(missing_ok=True)
                    with patch.object(work, "modules", directories[0]):
                        code, out, err = work.run(registry, "--modules", str(directories[1]), "--json", str(result))
                    self.assertEqual((code, out), (2, ""))
                    self.assertIn("ambiguous guest module main.prx", err)
                    self.assertIn(str(first / "main.prx"), err)
                    self.assertIn(str(second / "main.prx"), err)
                    if exists:
                        self.assertEqual(result.read_bytes(), previous)
                    else:
                        self.assertFalse(result.exists())

    def test_identical_module_files_are_audited_once(self):
        work = self.work
        first, second = work.modules, work.root / "other-modules"
        second.mkdir()
        (work.libs / "libc.prx").write_bytes(exporting())
        image = build_elf([
            ("AAAAAAAAAAA", 0, GLOBAL_FUNCTION), ("BBBBBBBBBBB", 1, GLOBAL_FUNCTION)], ["libSceMissing.prx"])
        for directory in (first, second):
            (directory / "main.prx").write_bytes(image)
        (first / "consumer.prx").write_bytes(build_elf([("BBBBBBBBBBB", 0, GLOBAL_FUNCTION)]))
        registry, result = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [])
        for directories in ((first, second, first), (second, first, second)):
            with self.subTest(directories=directories), patch.object(work, "modules", directories[0]):
                extra = [argument for directory in directories[1:] for argument in ("--modules", str(directory))]
                code, _, err = work.run(registry, *extra, "--json", str(result))
                self.assertEqual((code, err), (1, ""))
                data = json.loads(result.read_text())
                self.assertEqual((data["references"], data["unique_imports"]), (2, 2))
                self.assertEqual(data["unique_by_class"], {"implemented": 1, "partial": 0, "stub": 0, "absent": 1, "module": 0})
                self.assertEqual(data["references_by_class"], data["unique_by_class"])
                self.assertEqual(data["missing_libraries"], {"libSceMissing.prx": 1})
                records = {record["nid"]: record for record in data["imports"]}
                self.assertEqual((records["AAAAAAAAAAA"]["class"], records["AAAAAAAAAAA"]["references"]), ("absent", 1))
                self.assertEqual((records["BBBBBBBBBBB"]["class"], records["BBBBBBBBBBB"]["providers"]), ("implemented", ["main.prx"]))

    def test_module_files_must_be_elf(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting())
        (work.modules / "guest.prx").write_bytes(build_pe(["alpha"]))
        registry = work.root / "game.json"
        write_registry(registry, [])
        code, out, err = work.run(registry)
        self.assertEqual((code, out), (2, ""))
        self.assertIn("guest.prx", err)
        self.assertIn("ELF", err)

    def test_sectionless_module_imports_and_exports_are_audited(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        (work.modules / "stripped.prx").write_bytes(build_sectionless_elf([
            ("AAAAAAAAAAA", 0, GLOBAL_FUNCTION), ("BBBBBBBBBBB", 1, GLOBAL_FUNCTION)], ["libSceA.prx"]))
        (work.modules / "main.prx").write_bytes(build_elf([("BBBBBBBBBBB", 0, GLOBAL_FUNCTION)], []))
        registry = work.root / "game.json"
        write_registry(registry, [])
        result = work.root / "audit.json"
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (0, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["references"], 2)
        records = {(record["nid"], record["module"]): record for record in data["imports"]}
        self.assertEqual(records[("AAAAAAAAAAA", "stripped.prx")]["class"], "implemented")
        self.assertEqual(records[("BBBBBBBBBBB", "main.prx")]["class"], "implemented")

    def test_elf_with_out_of_file_section_table_uses_program_headers(self):
        path = Path("module.prx")
        image = build_sectionless_elf([
            ("AAAAAAAAAAA", 0, GLOBAL_FUNCTION), ("BBBBBBBBBBB", 1, GLOBAL_FUNCTION)], ["libSceA.prx"])
        expected_imports = import_audit.elf_imports(path, image)
        expected_exports = import_audit.elf_exports(path, image)
        self.assertEqual(expected_imports, ({"AAAAAAAAAAA": False}, {"libSceA.prx"}))
        self.assertEqual(expected_exports, {"BBBBBBBBBBB"})
        for section_offset in (len(image), len(image) + 64):
            for section_count in (1, 0):
                modified = bytearray(image)
                struct.pack_into("<Q", modified, 40, section_offset)
                struct.pack_into("<HH", modified, 58, 64, section_count)
                for reader, expected in ((import_audit.elf_imports, expected_imports), (import_audit.elf_exports, expected_exports)):
                    with self.subTest(section_offset=section_offset, section_count=section_count, reader=reader.__name__):
                        self.assertEqual(reader(path, bytes(modified)), expected)

    def test_module_with_out_of_file_section_table_is_audited(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        module = work.modules / "stripped.prx"
        image = build_sectionless_elf([
            ("AAAAAAAAAAA", 0, GLOBAL_FUNCTION), ("BBBBBBBBBBB", 1, GLOBAL_FUNCTION)], ["libSceA.prx"])
        module.write_bytes(image)
        (work.modules / "main.prx").write_bytes(build_elf([("BBBBBBBBBBB", 0, GLOBAL_FUNCTION)]))
        registry = work.root / "game.json"
        write_registry(registry, [])
        result = work.root / "audit.json"
        code, expected_out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (0, ""))
        expected = json.loads(result.read_text())
        for section_offset in (len(image), len(image) + 64):
            for section_count in (1, 0):
                with self.subTest(section_offset=section_offset, section_count=section_count):
                    modified = bytearray(image)
                    struct.pack_into("<Q", modified, 40, section_offset)
                    struct.pack_into("<HH", modified, 58, 64, section_count)
                    module.write_bytes(modified)
                    code, out, err = work.run(registry, "--json", str(result))
                    self.assertEqual((code, err), (0, ""))
                    self.assertEqual(out, expected_out)
                    self.assertEqual(json.loads(result.read_text()), expected)

    def test_elf_with_truncated_section_table_is_rejected(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting())
        path = work.modules / "truncated.prx"
        image = build_sectionless_elf([
            ("AAAAAAAAAAA", 0, GLOBAL_FUNCTION), ("BBBBBBBBBBB", 1, GLOBAL_FUNCTION)])
        registry = work.root / "game.json"
        write_registry(registry, [])
        for section_count in (1, 0):
            modified = bytearray(image)
            struct.pack_into("<Q", modified, 40, len(image) - 32)
            struct.pack_into("<HH", modified, 58, 64, section_count)
            for reader in (import_audit.elf_imports, import_audit.elf_exports):
                with self.subTest(section_count=section_count, reader=reader.__name__):
                    with self.assertRaisesRegex(import_audit.AuditError, "lies outside the file"):
                        reader(path, bytes(modified))
            with self.subTest(section_count=section_count, reader="main"):
                path.write_bytes(modified)
                code, out, err = work.run(registry)
                self.assertEqual((code, out), (2, ""))
                self.assertIn(str(path), err)
                self.assertIn("lies outside the file", err)

    def test_elf_import_symbol_tables_reject_ranges_outside_the_file(self):
        original = build_elf([("alpha", 0, GLOBAL_FUNCTION)])
        for offset, size in ((len(original) + 1, 0), (2**64 - 1, 0),
                             (len(original) - 23, 24), (len(original), 24)):
            with self.subTest(offset=offset, size=size):
                with self.assertRaisesRegex(import_audit.AuditError, "dynamic symbol table.*outside the file"):
                    import_audit.elf_imports(Path("invalid-imports.prx"), with_elf_symbol_table_range(original, offset, size))

    def test_elf_import_symbol_tables_can_end_at_eof(self):
        original = build_elf([("alpha", 0, GLOBAL_FUNCTION)])
        empty = with_elf_symbol_table_range(original, len(original), 0)
        symbols, needed = import_audit.elf_imports(Path("empty.prx"), empty)
        self.assertFalse(symbols)
        self.assertFalse(needed)
        sections = struct.unpack_from("<Q", original, 40)[0]
        offset, size = struct.unpack_from("<QQ", original, sections + 64 + 24)
        relocated = with_elf_symbol_table_range(original + original[offset:offset + size], len(original), size)
        symbols, needed = import_audit.elf_imports(Path("relocated.prx"), relocated)
        self.assertEqual(set(symbols), {"alpha"})
        self.assertFalse(needed)

    def test_elf_dynamic_table_ranges_are_checked_before_the_terminator(self):
        for sectioned in (False, True):
            original = build_elf([], ["libc.prx"]) if sectioned else build_sectionless_elf([], ["libc.prx"])
            offset_field, size_field = elf_dynamic_range_fields(original)
            offset = struct.unpack_from("<Q", original, offset_field)[0]
            excessive_size = ((len(original) - offset) // 16 + 1) * 16
            for start, size in ((offset, excessive_size), (offset, 2**64 - 16),
                                (len(original) + 1, 0), (2**64 - 1, 16)):
                with self.subTest(sectioned=sectioned, offset=start, size=size):
                    image = bytearray(original)
                    struct.pack_into("<Q", image, offset_field, start)
                    struct.pack_into("<Q", image, size_field, size)
                    with self.assertRaisesRegex(import_audit.AuditError, "dynamic (segment|section).*outside the file"):
                        import_audit.elf_imports(Path("truncated.prx"), image)

    def test_elf_dynamic_tables_ending_at_eof_and_terminated_padding(self):
        for sectioned in (False, True):
            original = build_elf([], ["libc.prx"]) if sectioned else build_sectionless_elf([], ["libc.prx"])
            offset_field, size_field = elf_dynamic_range_fields(original)
            offset = struct.unpack_from("<Q", original, offset_field)[0]
            size = struct.unpack_from("<Q", original, size_field)[0]
            for padding in (b"", struct.pack("<qQ", 1, 2**64 - 1)):
                with self.subTest(sectioned=sectioned, padding=bool(padding)):
                    image = bytearray(original + original[offset:offset + size] + padding)
                    struct.pack_into("<Q", image, offset_field, len(original))
                    struct.pack_into("<Q", image, size_field, size + len(padding))
                    if not sectioned:
                        struct.pack_into("<QQ", image, 64 + 32, len(image), len(image))
                        struct.pack_into("<QQ", image, offset_field + 8, 0x400000 + len(original), 0x400000 + len(original))
                        struct.pack_into("<Q", image, size_field + 8, size + len(padding))
                    symbols, needed = import_audit.elf_imports(Path("valid.prx"), image)
                    self.assertFalse(symbols)
                    self.assertEqual(needed, {"libc.prx"})

    def test_invalid_elf_dynamic_ranges_preserve_the_previous_report(self):
        registry = self.work.root / "game.json"
        report = self.work.root / "audit.json"
        module = self.work.modules / "broken.prx"
        write_registry(registry, [])
        (self.work.libs / "libc.prx").write_bytes(exporting())
        cases = []
        for sectioned in (False, True):
            original = build_elf([], ["libc.prx"]) if sectioned else build_sectionless_elf([], ["libc.prx"])
            offset_field, size_field = elf_dynamic_range_fields(original)
            offset = struct.unpack_from("<Q", original, offset_field)[0]
            image = bytearray(original)
            struct.pack_into("<Q", image, size_field, ((len(image) - offset) // 16 + 1) * 16)
            cases.append(("dynamic section" if sectioned else "dynamic segment", image))
        original = build_elf([], ["libc.prx"])
        cases.append(("dynamic symbol table", with_elf_symbol_table_range(original, len(original) + 1, 0)))
        for table, image in cases:
            with self.subTest(table=table):
                module.write_bytes(image)
                report.write_bytes(b"previous report")
                code, output, error = self.work.run(registry, "--json", str(report))
                self.assertEqual((code, output), (2, ""))
                self.assertIn(str(module), error)
                self.assertIn(table, error)
                self.assertNotIn("Traceback", error)
                self.assertEqual(report.read_bytes(), b"previous report")

    def test_sectionless_elf_gnu_hash(self):
        image = build_sectionless_elf([
            ("AAAAAAAAAAA", 0, GLOBAL_FUNCTION), ("BBBBBBBBBBB", 1, GLOBAL_FUNCTION)],
            ["libSceA.prx"], gnu_hash=True)
        self.assertEqual(import_audit.elf_program_dynamic_symbols(Path("module.prx"), image),
                         ({"AAAAAAAAAAA": False}, {"BBBBBBBBBBB"}, {"libSceA.prx"}))

    def test_empty_gnu_hash_imports_from_relocations(self):
        image = build_empty_gnu_imports()
        path = Path("imports-only.prx")
        self.assertEqual(import_audit.elf_imports(path, image), ({"alpha": False, "beta": True}, {"libExample.prx"}))
        self.assertEqual(import_audit.elf_exports(path, image), set())

    def test_empty_gnu_hash_imports_from_sections(self):
        image = build_dual_metadata_elf([("alpha", 0, GLOBAL_FUNCTION), ("beta", 0, 0x21)], gnu_hash=True)
        struct.pack_into("<I", image, gnu_hash_chain_offset(image) - 4, 0)
        self.assertEqual(import_audit.elf_imports(Path("imports-only.prx"), image), ({"alpha": False, "beta": True}, set()))

    def test_empty_gnu_hash_missing_imports_fail_the_audit(self):
        registry, report = self.work.root / "game.json", self.work.root / "audit.json"
        write_registry(registry, [])
        (self.work.libs / "libExample.prx").write_bytes(exporting())
        (self.work.modules / "imports-only.prx").write_bytes(build_empty_gnu_imports())
        code, _, error = self.work.run(registry, "--json", str(report))
        self.assertEqual((code, error), (1, ""))
        data = json.loads(report.read_text())
        self.assertEqual(data["references"], 2)
        self.assertEqual({row["nid"]: row["class"] for row in data["imports"]}, {"alpha": "absent", "beta": "absent"})

    def test_empty_gnu_hash_ignores_inactive_relocations(self):
        for options in ({"kinds": (0, 7), "indices": (0xffffffff, 2)},
                        {"overrides": {7: 0xffffffffffffffff, 8: 0}}):
            with self.subTest(options=options):
                image = build_empty_gnu_imports(**options)
                self.assertEqual(import_audit.elf_imports(Path("module.prx"), image),
                                 ({"alpha": False, "beta": True}, {"libExample.prx"}))
        image = build_empty_gnu_imports(kinds=(0, 0), indices=(0xffffffff, 0xffffffff))
        self.assertEqual(import_audit.elf_imports(Path("module.prx"), image), ({}, {"libExample.prx"}))

    def test_empty_gnu_hash_rejects_invalid_relocations(self):
        cases = (({7: None}, "DT_RELA"), ({8: None}, "DT_RELA"), ({9: 16}, "DT_RELA"), ({8: 23}, "DT_RELA"),
                 ({2: None}, "DT_JMPREL"), ({20: None}, "DT_JMPREL"), ({20: 17}, "DT_JMPREL"),
                 ({2: 23}, "DT_JMPREL"), ({7: 0x500000}, "outside file-backed"),
                 ({23: 0x500000}, "outside file-backed"), ({17: 0x401000}, "DT_REL"))
        for overrides, message in cases:
            with self.subTest(overrides=overrides):
                with self.assertRaisesRegex(import_audit.AuditError, message):
                    import_audit.elf_imports(Path("invalid.prx"), build_empty_gnu_imports(overrides))
        with self.assertRaisesRegex(import_audit.AuditError, "dynamic symbol table.*outside file-backed"):
            import_audit.elf_imports(Path("invalid.prx"), build_empty_gnu_imports(indices=(0xffffffff, 2)))

    def test_sectionless_elf_rejects_conflicting_dynamic_metadata(self):
        path = Path("module.prx")
        symbols = [("AAAAAAAAAAA", 0, GLOBAL_FUNCTION), ("BBBBBBBBBBB", 1, GLOBAL_FUNCTION)]
        needed = ["libSceA.prx", "libSceB.prx"]
        for gnu_hash in (False, True):
            with self.subTest(gnu_hash=gnu_hash):
                image = build_sectionless_elf(symbols, needed, gnu_hash, extra_dynamic=((11, 24),))
                self.assertEqual(import_audit.elf_program_dynamic_symbols(path, image),
                                 ({"AAAAAAAAAAA": False}, {"BBBBBBBBBBB"}, set(needed)))
                image = build_sectionless_elf(symbols, needed, gnu_hash, extra_dynamic=((11, 16), (11, 24)))
                with self.assertRaisesRegex(import_audit.AuditError, r"module\.prx: conflicting duplicate DT_SYMENT"):
                    import_audit.elf_program_dynamic_symbols(path, image)

    def test_sce_dynamic_tables_are_read_from_the_dynamic_library_data_segment(self):
        path = Path("libSceFios2.prx")
        image = build_sce_module([
            ("AAAAAAAAAAA#B#C", 0, GLOBAL_FUNCTION), ("DDDDDDDDDDD#B#C", 0, 0x22), ("EEEEEEEEEEE#C#C", 1, GLOBAL_FUNCTION),
            ("FFFFFFFFFFF#C#C", 2, LOCAL_FUNCTION)], ["libkernel.prx", "libSceSysmodule.prx"])
        expected = ({"AAAAAAAAAAA": False, "DDDDDDDDDDD": True}, {"EEEEEEEEEEE"}, {"libkernel.prx", "libSceSysmodule.prx"})
        self.assertEqual(import_audit.elf_program_dynamic_symbols(path, image), expected)
        self.assertEqual(import_audit.elf_imports(path, image), (expected[0], expected[2]))
        self.assertEqual(import_audit.elf_exports(path, image), expected[1])

    def test_standard_tables_beside_an_sce_symbol_table_size_are_read_as_standard(self):
        path = Path("module.prx")
        symbols = [("AAAAAAAAAAA#A#A", 0, GLOBAL_FUNCTION), ("BBBBBBBBBBB#A#A", 1, GLOBAL_FUNCTION)]
        expected = ({"AAAAAAAAAAA": False}, {"BBBBBBBBBBB"}, {"libSceA.prx"})
        for extra in (((0x6100003f, 72),), ((0x6100003f, 72), (0x6100003f, 48))):
            with self.subTest(extra=extra):
                for gnu_hash in (False, True):
                    image = build_sectionless_elf(symbols, ["libSceA.prx"], gnu_hash, extra_dynamic=extra)
                    self.assertEqual(import_audit.elf_program_dynamic_symbols(path, image), expected)

    def test_sce_dynamic_tables_are_validated(self):
        path = Path("module.prx")
        symbols = [("AAAAAAAAAAA#A#A", 0, GLOBAL_FUNCTION), ("BBBBBBBBBBB#A#A", 1, GLOBAL_FUNCTION)]
        size = len(build_sce_module(symbols))
        cases = (
            ("both standard and SCE", {"extra_dynamic": ((5, 0),)}),
            ("need one SCE dynamic library data segment, found 0", {"block_types": ()}),
            ("need one SCE dynamic library data segment, found 2", {"block_types": (0x61000000, 0x61000000)}),
            ("incomplete SCE dynamic string or symbol table", {"table_tags": ((0x61000035, 0), (0x61000037, 1), (0x61000039, 8), (0x6100003b, 24))}),
            ("incomplete SCE dynamic string or symbol table", {"table_tags": ((0x61000035, 0), (0x61000037, 1), (0x61000039, 8), (0x6100003b, 16), (0x6100003f, 48))}),
            ("incomplete SCE dynamic string or symbol table", {"table_tags": ((0x61000035, 0), (0x61000037, 1), (0x61000039, 8), (0x6100003b, 24), (0x6100003f, 40))}),
            ("incomplete SCE dynamic string or symbol table", {"table_tags": ((0x61000035, 0), (0x61000037, 0), (0x61000039, 8), (0x6100003b, 24), (0x6100003f, 48))}),
            ("SCE dynamic string table at 0x0 with size 4096 lies outside", {"table_tags": ((0x61000035, 0), (0x61000037, 4096), (0x61000039, 32), (0x6100003b, 24), (0x6100003f, 72))}),
            ("SCE dynamic symbol table at 0x1000 with size 72 lies outside", {"table_tags": ((0x61000035, 0), (0x61000037, 1), (0x61000039, 4096), (0x6100003b, 24), (0x6100003f, 72))}),
            ("conflicting duplicate DT_SCE_SYMTABSZ", {"extra_dynamic": ((0x6100003f, 48),)}),
        )
        self.assertLess(size, 4096)
        for message, options in cases:
            with self.subTest(message=message):
                with self.assertRaisesRegex(import_audit.AuditError, rf"module\.prx: .*{message}"):
                    import_audit.elf_program_dynamic_symbols(path, build_sce_module(symbols, **options))

    def test_sce_module_imports_and_exports_are_audited(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        (work.modules / "libSceFios2.prx").write_bytes(build_sce_module([
            ("AAAAAAAAAAA#B#B", 0, GLOBAL_FUNCTION), ("BBBBBBBBBBB#C#C", 1, GLOBAL_FUNCTION)], ["libSceA.prx"]))
        (work.modules / "main.prx").write_bytes(build_elf([("BBBBBBBBBBB", 0, GLOBAL_FUNCTION)], []))
        registry = work.root / "game.json"
        write_registry(registry, [])
        result = work.root / "audit.json"
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (0, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["references"], 2)
        records = {(record["nid"], record["module"]): record for record in data["imports"]}
        self.assertEqual(records[("AAAAAAAAAAA", "libSceFios2.prx")]["class"], "implemented")
        self.assertEqual(records[("BBBBBBBBBBB", "main.prx")]["class"], "implemented")

    def test_elf_sections_must_agree_with_runtime_symbol_inventory(self):
        symbols = [("alpha", 0, GLOBAL_FUNCTION), ("beta", 1, GLOBAL_FUNCTION)]
        for gnu_hash in (False, True):
            for conflict in ("symbols", "strings", "weakness", "needed"):
                with self.subTest(gnu_hash=gnu_hash, conflict=conflict):
                    image = build_dual_metadata_elf(symbols, ["libExample.prx"], gnu_hash, conflict)
                    with self.assertRaisesRegex(import_audit.AuditError, "disagree with PT_DYNAMIC"):
                        import_audit.elf_imports(Path("module.prx"), image)
                    if conflict in ("symbols", "strings"):
                        with self.assertRaisesRegex(import_audit.AuditError, "disagree with PT_DYNAMIC"):
                            import_audit.elf_exports(Path("module.prx"), image)

    def test_partial_section_tables_preserve_runtime_inventory(self):
        path = Path("partial.prx")
        symbols = [("alpha", 0, GLOBAL_FUNCTION), ("weak", 0, 0x22), ("beta", 1, GLOBAL_FUNCTION)]
        for gnu_hash in (False, True):
            for omitted in ((1,), (3,), (1, 3)):
                with self.subTest(gnu_hash=gnu_hash, omitted=omitted):
                    image = build_dual_metadata_elf(symbols, ["libExample.prx"], gnu_hash)
                    sections = struct.unpack_from("<Q", image, 40)[0]
                    for index in omitted:
                        struct.pack_into("<I", image, sections + index * 64 + 4, 1)
                    self.assertEqual(import_audit.elf_imports(path, image), ({"alpha": False, "weak": True}, {"libExample.prx"}))
                    self.assertEqual(import_audit.elf_exports(path, image), {"beta"})

    def test_sce_tables_with_unrelated_sections_supply_imports_and_exports(self):
        path = Path("console.prx")
        image = bytearray(build_sce_module([("alpha#A#B", 0, GLOBAL_FUNCTION),
                                            ("beta#A#A", 1, GLOBAL_FUNCTION)], ["libExample.prx"]))
        sections = len(image)
        image.extend(bytes(2 * 64))
        struct.pack_into("<Q", image, 40, sections)
        struct.pack_into("<HH", image, 58, 64, 2)
        struct.pack_into("<I", image, sections + 64 + 4, 1)
        self.assertEqual(import_audit.elf_imports(path, image), ({"alpha": False}, {"libExample.prx"}))
        self.assertEqual(import_audit.elf_exports(path, image), {"beta"})

    def test_remaining_sections_still_detect_inventory_conflicts(self):
        path = Path("partial.prx")
        symbols = [("alpha", 0, GLOBAL_FUNCTION), ("beta", 1, GLOBAL_FUNCTION)]
        for conflict, omit in (("symbols", 3), ("needed", 1)):
            with self.subTest(conflict=conflict):
                image = build_dual_metadata_elf(symbols, ["libExample.prx"], conflict=conflict)
                sections = struct.unpack_from("<Q", image, 40)[0]
                struct.pack_into("<I", image, sections + omit * 64 + 4, 1)
                with self.assertRaisesRegex(import_audit.AuditError, "disagree with PT_DYNAMIC"):
                    import_audit.elf_imports(path, image)
                if conflict == "symbols":
                    with self.assertRaisesRegex(import_audit.AuditError, "disagree with PT_DYNAMIC"):
                        import_audit.elf_exports(path, image)

    def test_missing_symbol_section_cannot_bound_an_unhashed_runtime_table(self):
        image = build_dual_metadata_elf([("beta", 1, GLOBAL_FUNCTION)])
        sections = struct.unpack_from("<Q", image, 40)[0]
        struct.pack_into("<I", image, sections + 64 + 4, 1)
        dynamic = struct.unpack_from("<IIQQQQQQ", image, 120)
        for position in range(dynamic[2], dynamic[2] + dynamic[5], 16):
            if struct.unpack_from("<q", image, position)[0] == 4:
                struct.pack_into("<q", image, position, 0x70000000)
        for reader in (import_audit.elf_imports, import_audit.elf_exports):
            with self.subTest(reader=reader.__name__), self.assertRaisesRegex(import_audit.AuditError, "no supported hash"):
                reader(Path("unhashed.prx"), image)

    def test_matching_elf_views_and_section_only_inventory_remain_supported(self):
        symbols = [("alpha", 0, GLOBAL_FUNCTION), ("beta", 1, GLOBAL_FUNCTION)]
        for gnu_hash in (False, True):
            with self.subTest(gnu_hash=gnu_hash):
                image = build_dual_metadata_elf(symbols, ["libExample.prx"], gnu_hash)
                self.assertEqual(import_audit.elf_imports(Path("module.prx"), image), ({"alpha": False}, {"libExample.prx"}))
                self.assertEqual(import_audit.elf_exports(Path("module.prx"), image), {"beta"})
                dynamic = struct.unpack_from("<IIQQQQQQ", image, 120)
                for position in range(dynamic[2], dynamic[2] + dynamic[5], 16):
                    tag = struct.unpack_from("<q", image, position)[0]
                    if tag in (4, 0x6ffffef5):
                        struct.pack_into("<q", image, position, 0x70000000)
                self.assertEqual(import_audit.elf_imports(Path("unhashed.prx"), image), ({"alpha": False}, {"libExample.prx"}))
                self.assertEqual(import_audit.elf_exports(Path("unhashed.prx"), image), {"beta"})
        image = build_dual_metadata_elf([], ["libExample.prx"])
        dynamic = struct.unpack_from("<IIQQQQQQ", image, 120)
        for position in range(dynamic[2], dynamic[2] + dynamic[5], 16):
            if struct.unpack_from("<q", image, position)[0] in (4, 6, 11):
                struct.pack_into("<q", image, position, 0x70000000 + position)
        sections = struct.unpack_from("<Q", image, 40)[0]
        struct.pack_into("<I", image, sections + 64 + 4, 0)
        self.assertEqual(import_audit.elf_imports(Path("dependencies-only.prx"), image), ({}, {"libExample.prx"}))
        self.assertEqual(import_audit.elf_exports(Path("dependencies-only.prx"), image), set())
        image = build_elf(symbols, ["libExample.prx"])
        self.assertEqual(import_audit.elf_imports(Path("section-only.prx"), image), ({"alpha": False}, {"libExample.prx"}))
        self.assertEqual(import_audit.elf_exports(Path("section-only.prx"), image), {"beta"})

    def test_contradictory_elf_module_cannot_publish_a_clean_audit(self):
        work = self.work
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        registry.write_text("[]", encoding="utf-8")
        (work.libs / "libExample.prx").write_bytes(build_pe(["BBBBBBBBBBB"]))
        module = work.modules / "libGuest.prx"
        module.write_bytes(build_dual_metadata_elf([("AAAAAAAAAAA", 0, GLOBAL_FUNCTION)], ["libExample.prx"], conflict="symbols"))
        report.write_bytes(b"previous audit")
        code, output, errors = work.run(registry, "--json", str(report))
        self.assertEqual((code, output), (2, ""))
        self.assertIn("disagree with PT_DYNAMIC", errors)
        self.assertIn(str(module), errors)
        self.assertNotIn("Traceback", errors)
        self.assertEqual(report.read_bytes(), b"previous audit")

    def test_sectionless_elf_gnu_hash_reads_each_chain_entry_once(self):
        symbols = [(f"symbol{index}", int(index != 0), GLOBAL_FUNCTION) for index in range(32)]
        expected = ({"symbol0": False}, {name for name, section, _ in symbols if section}, {"libSceA.prx"})
        for buckets, terminator in (((1,) * 32, None), (tuple(range(32, 0, -1)), None), ((17, 1, 0, 17), 16)):
            with self.subTest(buckets=buckets, terminator=terminator):
                image = bytearray(build_sectionless_elf(symbols, ["libSceA.prx"], gnu_hash=True, gnu_buckets=buckets))
                chain_offset = gnu_hash_chain_offset(image)
                if terminator is not None:
                    struct.pack_into("<I", image, chain_offset + (terminator - 1) * 4, 1)
                with patch.object(import_audit, "unpack", wraps=import_audit.unpack) as unpack:
                    self.assertEqual(import_audit.elf_program_dynamic_symbols(Path("module.prx"), image), expected)
                chain_reads = [call.args[2] for call in unpack.call_args_list
                               if call.args[0] == "<I" and chain_offset <= call.args[2] < chain_offset + len(symbols) * 4]
                self.assertEqual(len(chain_reads), len(symbols))
                self.assertEqual(set(chain_reads), set(range(chain_offset, chain_offset + len(symbols) * 4, 4)))

    def test_sectionless_elf_gnu_hash_empty_buckets(self):
        for buckets in ((), (0,), (0, 0, 0)):
            with self.subTest(buckets=buckets):
                image = build_sectionless_elf([], gnu_hash=True, gnu_buckets=buckets)
                chain_offset = gnu_hash_chain_offset(image)
                with patch.object(import_audit, "unpack", wraps=import_audit.unpack) as unpack:
                    self.assertEqual(import_audit.elf_program_dynamic_symbols(Path("module.prx"), image), ({}, set(), set()))
                self.assertFalse(any(call.args[0] == "<I" and chain_offset <= call.args[2] < len(image)
                                     for call in unpack.call_args_list))

    def test_sectionless_elf_gnu_hash_requires_file_backed_chains(self):
        symbols = [(f"symbol{index}", 1, GLOBAL_FUNCTION) for index in range(4)]
        for buckets in ((1, 1), (3, 1, 2)):
            for terminated in (False, True):
                image = bytearray(build_sectionless_elf(symbols, gnu_hash=True, gnu_buckets=buckets))
                chain_offset = gnu_hash_chain_offset(image)
                chain_end = chain_offset + len(symbols) * 4
                if not terminated:
                    struct.pack_into("<I", image, chain_end - 4, 0)
                file_size = chain_end - int(terminated)
                struct.pack_into("<QQ", image, 64 + 32, file_size, file_size)
                for reader in (import_audit.elf_exports, import_audit.elf_imports):
                    with self.subTest(buckets=buckets, terminated=terminated, reader=reader.__name__):
                        with self.assertRaisesRegex(import_audit.AuditError, "GNU hash chain.*outside file-backed"):
                            reader(Path("unmapped-chain.prx"), image)

    def test_sectionless_hash_metadata_must_be_file_backed(self):
        for gnu_hash in (False, True):
            image = bytearray(build_sectionless_elf([("AAAAAAAAAAA", 1, GLOBAL_FUNCTION)], gnu_hash=gnu_hash))
            load = list(struct.unpack_from("<IIQQQQQQ", image, 64))
            dynamic = list(struct.unpack_from("<IIQQQQQQ", image, 120))
            tags = dict(struct.unpack_from("<qQ", image, position)
                        for position in range(dynamic[2], dynamic[2] + dynamic[5], 16))
            address = tags[0x6ffffef5 if gnu_hash else 4]
            offset = address - load[3] + load[2]
            load[5] = load[6] = offset + (24 if gnu_hash else 8)
            if gnu_hash:
                struct.pack_into("<I", image, offset + 24, 0)
            dynamic[3] += 0x1000
            dynamic[4] = dynamic[3]
            second = [1, 4, dynamic[2], dynamic[3], dynamic[4], dynamic[5], dynamic[5], 1]
            table = len(image)
            for header in (load, second, dynamic):
                image.extend(struct.pack("<IIQQQQQQ", *header))
            struct.pack_into("<Q", image, 32, table)
            struct.pack_into("<H", image, 56, 3)
            for reader in (import_audit.elf_exports, import_audit.elf_imports):
                with self.subTest(gnu_hash=gnu_hash, reader=reader.__name__):
                    with self.assertRaisesRegex(import_audit.AuditError, "hash"):
                        reader(Path("unmapped-hash.prx"), image)

    def test_module_symbol_suffix_is_stripped(self):
        work = self.work
        exported = nid_names.compute_nid("sceRealName")
        (work.libs / "libSceA.prx").write_bytes(exporting(exported))
        (work.modules / "main.prx").write_bytes(build_elf([
            (exported + "#lib#mod", 0, GLOBAL_FUNCTION)], []))
        registry = work.root / "game.json"
        write_registry(registry, [])
        result = work.root / "audit.json"
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (0, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["unique_by_class"], {"implemented": 1, "partial": 0, "stub": 0, "absent": 0, "module": 0})
        self.assertEqual(data["references"], 1)

    def test_module_export_suffix_is_stripped_with_and_without_sections(self):
        work = self.work
        nid = nid_names.compute_nid("sceModuleCall")
        (work.libs / "libSceA.prx").write_bytes(exporting())
        (work.modules / "consumer.prx").write_bytes(build_elf([
            (nid + "#import#module", 0, GLOBAL_FUNCTION)]))
        provider = work.modules / "provider.prx"
        registry, result = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [])
        symbols = [(nid + "#export#module", 1, GLOBAL_FUNCTION)]
        for layout, image in (("sections", build_elf(symbols)),
                              ("sysv", build_sectionless_elf(symbols)),
                              ("gnu", build_sectionless_elf(symbols, gnu_hash=True))):
            with self.subTest(layout=layout):
                provider.write_bytes(image)
                code, out, err = work.run(registry, "--json", str(result))
                self.assertEqual((code, err), (0, ""))
                record, = json.loads(result.read_text())["imports"]
                self.assertEqual((record["nid"], record["class"], record["providers"]),
                                 (nid, "implemented", ["provider.prx"]))
                self.assertEqual(record["module"], "consumer.prx")
        provider.write_bytes(exporting(nid + "other#export#module"))
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        record, = json.loads(result.read_text())["imports"]
        self.assertEqual((record["nid"], record["class"], record["providers"]), (nid, "absent", []))

    def test_unscoped_registry_imports_use_guest_module_exports(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting(nid_names.compute_nid("strlen")))
        provider = work.modules / "provider.prx.guest.prx"
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        names = [MESSAGE_NID + "#export#module", "strlen"]
        symbols = [(name, 1, GLOBAL_FUNCTION) for name in names]
        entries = [(MESSAGE_NID + "#import#module", ""), (MESSAGE_NID, ""),
                   (MESSAGE_NAME, ""), ("strlen", "")]
        for layout, image in (("sections", build_elf(symbols)),
                              ("sysv", build_sectionless_elf(symbols)),
                              ("gnu", build_sectionless_elf(symbols, gnu_hash=True)),
                              ("pe", build_pe(sorted(names)))):
            for unresolved in (False, True):
                with self.subTest(layout=layout, unresolved=unresolved):
                    provider.write_bytes(image)
                    write_registry(registry, entries + ([("missing_function", "")] if unresolved else []))
                    code, _, err = work.run(registry, "--json", str(result))
                    self.assertEqual((code, err), (int(unresolved), ""))
                    data = json.loads(result.read_text())
                    self.assertEqual(data["references"], 4 + int(unresolved))
                    self.assertEqual(data["unique_by_class"],
                                     {"implemented": 3, "partial": 0, "stub": 0, "absent": int(unresolved), "module": 0})
                    records = {record["nid"]: record for record in data["imports"]}
                    for symbol in (MESSAGE_NID, MESSAGE_NAME, "strlen"):
                        self.assertEqual(records[symbol]["providers"], [provider.name])
                        self.assertFalse(records[symbol]["library_mismatch"])
                    self.assertEqual(records[MESSAGE_NID]["references"], 2)
                    self.assertEqual(data["missing_libraries"], {})
                    self.assertEqual(data["stops"][0]["nid"], "missing_function" if unresolved else None)

    def test_named_registry_import_does_not_use_unrelated_guest_export(self):
        work = self.work
        (work.libs / "libSceExpected.prx").write_bytes(exporting())
        (work.modules / "other.prx").write_bytes(exporting(MESSAGE_NID))
        registry, result = work.root / "game.registry.json", work.root / "audit.json"
        write_registry(registry, [(MESSAGE_NID, "libSceExpected.prx")])
        code, _, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(result.read_text())
        record, = data["imports"]
        self.assertEqual((record["class"], record["providers"]), ("absent", []))
        self.assertEqual(data["stops"][0]["nid"], MESSAGE_NID)

    def test_clean_audit_exits_zero_and_empty_registry_is_empty(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "clean.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        self.assertEqual(work.run(registry)[0], 0)
        write_registry(registry, [])
        result = work.root / "empty.json"
        code, out, _ = work.run(registry, "--json", str(result))
        data = json.loads(result.read_text())
        self.assertEqual((code, data["references"], data["unique_imports"], data["imports"]), (0, 0, 0, []))
        self.assertIn("0 references, 0 unique imports", out)

    def test_current_stop_is_the_first_unresolved_import(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "game.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx"), ("BBBBBBBBBBB", "libSceA.prx"), ("CCCCCCCCCCC", "libSceA.prx")])
        result = work.root / "audit.json"
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["stops"], [{"registry": str(registry), "nid": "BBBBBBBBBBB", "library": "libSceA.prx", "name": None}])
        self.assertIn("Current stop (first unresolved import, in registry order)", out)
        self.assertIn("BBBBBBBBBBB", out)

    def test_current_stop_is_none_when_every_import_resolves(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "clean.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        result = work.root / "audit.json"
        code, out, _ = work.run(registry, "--json", str(result))
        self.assertEqual(code, 0)
        data = json.loads(result.read_text())
        self.assertEqual(data["stops"], [{"registry": str(registry), "nid": None, "library": None, "name": None}])
        self.assertIn(f"  {registry}: none", out)

    def test_current_stop_preserves_name_verification(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry, names, report = work.root / "game.json", work.root / "aerolib.csv", work.root / "audit.json"
        names.write_text(f"{MESSAGE_NID} {MESSAGE_NAME}\nDDDDDDDDDDD wrongname\n", encoding="utf-8")
        write_registry(registry, [("DDDDDDDDDDD", "libSceA.prx")])
        code, _, err = work.run(registry, "--names", str(names), "--json", str(report))
        self.assertEqual((code, err), (1, ""))
        stop, = json.loads(report.read_text())["stops"]
        self.assertEqual(stop["name"], "wrongname")
        self.assertIs(stop["name_verified"], False)

        write_registry(registry, [(MESSAGE_NID, "libSceA.prx")])
        code, _, err = work.run(registry, "--names", str(names), "--json", str(report))
        self.assertEqual((code, err), (1, ""))
        stop, = json.loads(report.read_text())["stops"]
        self.assertEqual(stop["name"], MESSAGE_NAME)
        self.assertIs(stop["name_verified"], True)

    def test_duplicate_import_strength_is_order_independent(self):
        for strengths in ((False, True), (True, False), (False, False), (True, True)):
            with self.subTest(strengths=strengths):
                imports = [("AAAAAAAAAAA", "libSceA.prx", weak) for weak in strengths]
                records, _ = import_audit.audit(imports, {}, {}, set(), set())
                self.assertEqual(len(records), 1)
                self.assertEqual(records[0]["references"], 2)
                self.assertEqual(records[0]["weak"], all(strengths))
                stop = import_audit.current_stop(imports, records)
                if all(strengths):
                    self.assertIsNone(stop)
                else:
                    self.assertIs(stop, records[0])
                    self.assertFalse(stop["weak"])


    def test_a_weak_unresolved_import_is_not_a_stop(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "game.json"
        write_registry(registry, [("BBBBBBBBBBB", "libSceA.prx", True), ("CCCCCCCCCCC", "libSceA.prx")])
        result = work.root / "audit.json"
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["stops"], [{"registry": str(registry), "nid": "CCCCCCCCCCC", "library": "libSceA.prx", "name": None}])

    def test_removing_an_export_flips_the_class(self):
        work = self.work
        registry = work.root / "game.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        self.assertEqual(work.run(registry)[0], 0)
        (work.libs / "libSceA.prx").write_bytes(exporting("ZZZZZZZZZZZ"))
        code, out, _ = work.run(registry)
        self.assertEqual(code, 1)
        self.assertIn("AAAAAAAAAAA", out)

    def test_needed_library_without_imports_is_reported(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "game.registry.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        needed = work.root / "game.needed.json"
        needed.write_text(json.dumps(["libSceA.prx", "Party.prx", "Party.prx"]))
        result = work.root / "audit.json"
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["missing_libraries"], {"Party.prx": 0})
        self.assertEqual((data["references"], data["unique_imports"]), (1, 1))
        self.assertIn("Party.prx: 0 imports", out)
        self.assertEqual(data["needed_libraries"], ["Party.prx", "libSceA.prx"])
        (work.modules / "Party.prx").write_bytes(exporting())
        self.assertEqual(work.run(registry)[0], 0)
        (work.modules / "Party.prx").unlink()
        (work.libs / "Party.prx").write_bytes(exporting())
        self.assertEqual(work.run(registry)[0], 0)

    def test_needed_libraries_from_empty_and_module_registries(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting())
        registry = work.root / "game.registry.json"
        module_registry = work.root / "game.engine.prx.guest.prx.registry.json"
        write_registry(registry, [])
        write_registry(module_registry, [])
        (work.root / "game.needed.json").write_text('["Party.prx"]')
        (work.root / "game.engine.prx.guest.prx.needed.json").write_text('["Party.prx", "libSceOther.prx"]')
        result = work.root / "audit.json"
        code, out, err = work.run(registry, "--json", str(result), registries=[module_registry])
        self.assertEqual((code, err), (1, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["missing_libraries"], {"Party.prx": 0, "libSceOther.prx": 0})
        self.assertEqual((data["references"], data["unique_imports"], data["imports"]), (0, 0, []))
        self.assertIn("0 references, 0 unique imports", out)

    def test_invalid_needed_registry_fails_instead_of_ignoring_it(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting())
        registry = work.root / "game.registry.json"
        write_registry(registry, [])
        needed = work.root / "game.needed.json"
        for text in ('{', '{}', '[42]', '[""]'):
            with self.subTest(text=text):
                needed.write_text(text)
                code, out, err = work.run(registry)
                self.assertEqual((code, out), (2, ""))
                self.assertIn(str(needed), err)

    def test_json_output_cannot_overwrite_needed_registry(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting())
        registry = work.root / "game.registry.json"
        write_registry(registry, [])
        needed = work.root / "game.needed.json"
        needed.write_text('["Party.prx"]')
        alias = work.root / "needed-alias.json"
        os.link(needed, alias)
        for output in (needed, alias):
            with self.subTest(output=output):
                code, out, err = work.run(registry, "--json", str(output))
                self.assertEqual((code, out), (2, ""))
                self.assertIn("overwrite an input", err)
                self.assertEqual(needed.read_text(), '["Party.prx"]')

    def test_source_stubs(self):
        source = self.work.source
        write_source(source, "libSceTwin", STUB_SOURCE.format(name="sceTwinCall") + STUB_SOURCE.format(name="printf_nid_postfix"))
        write_source(source, "libSceTwin.native", DONE_SOURCE.format(name="sceTwinCall"))
        write_source(source, "libSceOnly", STUB_SOURCE.format(name="sceOnlyPending"))
        stubs = import_audit.source_stubs(source)
        twin = nid_names.compute_nid("sceTwinCall")
        self.assertEqual(stubs, {
            ("libSceTwin.prx", twin): "sceTwinCall",
            ("libSceTwin.prx", nid_names.compute_nid("printf")): "printf_nid_postfix",
            ("libSceOnly.prx", nid_names.compute_nid("sceOnlyPending")): "sceOnlyPending"})
        self.assertNotIn(("libSceTwin.native.prx", twin), stubs)
        self.assertNotEqual(nid_names.compute_nid("printf"), nid_names.compute_nid("printf_nid_postfix"))

    def test_source_stubs_decodes_source_with_utf8_bom(self):
        source = self.work.source
        write_source(source, "libSceBom", "\ufeff" + STUB_SOURCE.format(name="sceBomPending"))
        stubs = import_audit.source_stubs(source)
        self.assertEqual(stubs.get(("libSceBom.prx", nid_names.compute_nid("sceBomPending"))), "sceBomPending")

    def test_source_stubs_passes_decoded_text_without_bom_to_alias_scanner(self):
        source = self.work.source
        write_source(source, "libSceBomAlias", "\ufeff" + 'APS5_EXPORT("AAAAAAAAAAA", sceBomAlias);\n' + STUB_SOURCE.format(name="sceBomAlias"))
        seen = []
        real = nid_names.source_aliases

        def spy(text):
            seen.append(text)
            return real(text)

        with patch.object(nid_names, "source_aliases", spy):
            import_audit.source_stubs(source)
        self.assertTrue(seen)
        self.assertTrue(all(text.startswith("APS5_EXPORT(") for text in seen))

    def test_disambiguated_stubs_use_the_nid_of_their_symbol(self):
        source = self.work.source
        write_source(source, "libkernel", STUB_SOURCE.format(name="fstat_nid_disambig1_nid_postfix")
                     + STUB_SOURCE.format(name="pwrite_nid_disambig12") + STUB_SOURCE.format(name="sceKeep_nid_disambigA"))
        stubs = import_audit.source_stubs(source)
        fstat = nid_names.compute_nid("fstat")
        self.assertEqual(stubs, {
            ("libkernel.prx", fstat): "fstat_nid_disambig1_nid_postfix",
            ("libkernel.prx", nid_names.compute_nid("pwrite")): "pwrite_nid_disambig12",
            ("libkernel.prx", nid_names.compute_nid("sceKeep_nid_disambigA")): "sceKeep_nid_disambigA"})
        records, _ = import_audit.audit([(fstat, "libkernel.prx", False)], {fstat: ["libkernel.prx"]}, stubs, {"libkernel.prx"}, set())
        self.assertEqual((records[0]["class"], records[0]["name"]), ("stub", "fstat_nid_disambig1_nid_postfix"))

    def test_stub_in_one_library_is_not_hidden_by_another(self):
        source = self.work.source
        write_source(source, "libA", DONE_SOURCE.format(name="sceTwinCall"))
        write_source(source, "libB", STUB_SOURCE.format(name="sceTwinCall"))
        nid = nid_names.compute_nid("sceTwinCall")
        stubs = import_audit.source_stubs(source)
        exports = {nid: ["libA.prx", "libB.prx"]}
        records, _ = import_audit.audit([(nid, "libB.prx", False)], {nid: ["libB.prx"]}, stubs, {"libB.prx"}, set())
        self.assertEqual((records[0]["class"], records[0]["name"]), ("stub", "sceTwinCall"))
        records, _ = import_audit.audit([(nid, "libA.prx", False)], {nid: ["libA.prx"]}, stubs, {"libA.prx"}, set())
        self.assertEqual((records[0]["class"], records[0]["name"]), ("implemented", None))
        records, _ = import_audit.audit([(nid, "libB.prx", False)], exports, stubs, {"libA.prx", "libB.prx"}, set())
        self.assertEqual(records[0]["class"], "implemented")

    def test_cmake_shared_library_preserves_stub_names_and_implemented_exports(self):
        work = self.work
        owner, library = "libZOwner", "libAOwner.native"
        pending, runtime, live = "scePending", "printf_nid_postfix", "sceLive"
        alias_nid, alias_name = "AAAAAAAAAAA", "sceOwnerUnknown"
        write_source(work.source, owner, STUB_SOURCE.format(name=pending) + STUB_SOURCE.format(name=runtime)
                     + f'APS5_EXPORT("{alias_nid}", {alias_name});\n' + STUB_SOURCE.format(name=alias_name)
                     + DONE_SOURCE.format(name=live))
        shared = work.source / library
        shared.mkdir()
        (shared / "CMakeLists.txt").write_text(f'include(${{CMAKE_CURRENT_SOURCE_DIR}}/../{owner}/OwnerLibrary.cmake)\n')
        expected = {nid_names.compute_nid(pending): pending, nid_names.compute_nid("printf"): runtime, alias_nid: alias_name}
        live_nid = nid_names.compute_nid(live)
        (work.libs / (library + ".prx")).write_bytes(exporting(*expected, live_nid))
        registry, result = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [(nid, library + ".prx") for nid in [*expected, live_nid]])
        code, _, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (0, ""))
        records = {record["nid"]: record for record in json.loads(result.read_text())["imports"]}
        self.assertEqual({nid: (records[nid]["class"], records[nid]["name"]) for nid in expected},
                         {nid: ("stub", name) for nid, name in expected.items()})
        self.assertEqual((records[live_nid]["class"], records[live_nid]["name"]), ("implemented", None))

    def test_source_include_shared_library_preserves_stubs(self):
        source = self.work.source
        write_source(source, "libOwner", STUB_SOURCE.format(name="scePending"))
        write_source(source, "libShared", '#include "prx/libOwner/Export.cpp"\n')
        nid = nid_names.compute_nid("scePending")
        self.assertEqual(import_audit.source_stubs(source), {
            ("libOwner.prx", nid): "scePending", ("libShared.prx", nid): "scePending"})

    def test_mixed_shared_cmake_provider_keeps_throwing_body_classes(self):
        source = self.work.source
        write_source(source, "libOwner", STUB_SOURCE.format(name="scePending") +
                     "int APS5_VABI scePartial(int value) { if (value) NotImplemented_nid_no_patch(__func__); return 0; }\n")
        write_source(source, "libMixed", STUB_SOURCE.format(name="sceLocalPending") + DONE_SOURCE.format(name="sceLocalReady"))
        (source / "libMixed/CMakeLists.txt").write_text('include(${CMAKE_CURRENT_SOURCE_DIR}/../libOwner/OwnerLibrary.cmake)\n')
        stubs, partial = import_audit.source_stub_classes(source)
        pending, guarded, local, ready = (nid_names.compute_nid(name) for name in
                                          ("scePending", "scePartial", "sceLocalPending", "sceLocalReady"))
        exports = {pending: ["libOwner.prx", "libMixed.prx"], guarded: ["libOwner.prx", "libMixed.prx"],
                   local: ["libMixed.prx"], ready: ["libMixed.prx"]}
        records, _ = import_audit.audit([(nid, None, False) for nid in exports], exports, stubs,
                                       {"libOwner.prx", "libMixed.prx"}, set(), partial=partial)
        self.assertEqual({row["nid"]: row["class"] for row in records},
                         {pending: "stub", guarded: "partial", local: "stub", ready: "implemented"})

    def test_mixed_shared_source_include_keeps_explicit_alias(self):
        source = self.work.source
        write_source(source, "libOwner", 'APS5_EXPORT("AAAAAAAAAAA", scePending);\n' + STUB_SOURCE.format(name="scePending"))
        write_source(source, "libMixed", '#include "prx/libOwner/Export.cpp"\n' + DONE_SOURCE.format(name="sceLocalReady"))
        stubs, partial = import_audit.source_stub_classes(source)
        self.assertEqual(stubs, {(library + ".prx", "AAAAAAAAAAA"): "scePending" for library in ("libOwner", "libMixed")})
        self.assertEqual(partial, set())

    def test_mixed_shared_sources_inherit_every_owner_transitively(self):
        source = self.work.source
        write_source(source, "libOwnerA", STUB_SOURCE.format(name="scePending"))
        write_source(source, "libOwnerB", "int APS5_VABI scePartial(int value) { if (value) NotImplemented_nid_no_patch(__func__); return 0; }\n")
        write_source(source, "libMixed", DONE_SOURCE.format(name="sceLocalReady"))
        (source / "libMixed/CMakeLists.txt").write_text(
            'include(${CMAKE_CURRENT_SOURCE_DIR}/../libOwnerA/OwnerLibrary.cmake)\n'
            'include(${CMAKE_CURRENT_SOURCE_DIR}/../libOwnerB/OwnerLibrary.cmake)\n')
        leaf = source / "libLeaf"
        leaf.mkdir()
        (leaf / "CMakeLists.txt").write_text('include(${CMAKE_CURRENT_SOURCE_DIR}/../libMixed/OwnerLibrary.cmake)\n')
        stubs, partial = import_audit.source_stub_classes(source)
        pending, guarded = nid_names.compute_nid("scePending"), nid_names.compute_nid("scePartial")
        self.assertEqual(set(stubs), {(library + ".prx", nid) for nid, libraries in
                                     ((pending, ("libOwnerA", "libMixed", "libLeaf")),
                                      (guarded, ("libOwnerB", "libMixed", "libLeaf"))) for library in libraries})
        self.assertEqual(partial, {(library + ".prx", guarded) for library in ("libOwnerB", "libMixed", "libLeaf")})

    def test_mixed_shared_source_cycle_fails(self):
        source = self.work.source
        for library, owner in (("libA", "libB"), ("libB", "libA")):
            write_source(source, library, STUB_SOURCE.format(name="sce" + library))
            (source / library / "CMakeLists.txt").write_text(f'include(${{CMAKE_CURRENT_SOURCE_DIR}}/../{owner}/OwnerLibrary.cmake)\n')
        with self.assertRaisesRegex(import_audit.AuditError, "shared source cycle.*libA.*libB"):
            import_audit.source_stub_classes(source)

    def test_transitive_shared_library_preserves_stubs(self):
        source = self.work.source
        write_source(source, "libZOwner", STUB_SOURCE.format(name="scePending"))
        for library, owner in (("libA", "libB"), ("libB", "libZOwner")):
            shared = source / library
            shared.mkdir()
            (shared / "CMakeLists.txt").write_text(f'include(${{CMAKE_CURRENT_SOURCE_DIR}}/../{owner}/OwnerLibrary.cmake)\n')
        nid = nid_names.compute_nid("scePending")
        self.assertEqual(import_audit.source_stubs(source), {
            (library + ".prx", nid): "scePending" for library in ("libA", "libB", "libZOwner")})

    def test_nested_callable_returns_do_not_make_unconditional_stubs_partial(self):
        prefixes = (
            "[] { return 1; };",
            "auto callback = [] { return 1; };",
            "auto callback = [saved = 1]() mutable noexcept -> int { return saved; };",
            "auto callback = []<typename T>(T value) -> T { return value; };",
            "auto callback = [saved = ({ auto nested = [] { return 1; }; nested(); })] { return saved; };",
            "auto value = [] { return 1; }();",
            "Consume([] { return 1; });",
            "if ([] { return true; }()) {}",
            "struct Local { int Value() { return 1; } };",
            "class Local { public: int Value() { return 1; } };",
        )
        source = self.work.source
        for prefix in prefixes:
            with self.subTest(prefix=prefix):
                write_source(source, "libScopes",
                             f"void Fail() {{ {prefix} NotImplemented_nid_no_patch(__func__); }}\n"
                             f"int APS5_VABI sceDirect() {{ {prefix} NotImplemented_nid_no_patch(__func__); return 0; }}\n"
                             "int APS5_VABI sceWrapped() { Fail(); return 0; }\n")
                expected = {("libScopes.prx", nid_names.compute_nid(name)): name for name in ("sceDirect", "sceWrapped")}
                self.assertEqual(import_audit.source_stub_classes(source), (expected, set()))

    def test_outer_function_exits_remain_partial_beside_nested_callables(self):
        exits = (
            "return;",
            "if (value) return;",
            "if (value) { return; }",
            "if (value) { auto nested = [] { return 1; }; return; }",
            "exit_label: return;",
            "exit_label: { return; }",
            "[[likely]] if (value) return;",
            "[[likely]] if (value) { return; }",
            "GUARDED(value) { return; }",
            "({ if (value) return; });",
            "auto captured = [saved = ({ if (value) return; 1; })] { return saved; };",
            "auto captured = [saved = ({ auto nested = [] { return 1; }; if (value) return; nested(); })] { return saved; };",
            "int saved[] = {1}; auto captured = [first = saved[0], other = ({ if (value) return; 1; })] { return first + other; };",
            "if (value) goto done;",
        )
        source = self.work.source
        for exit_statement in exits:
            with self.subTest(exit_statement=exit_statement):
                write_source(source, "libScopes",
                             "#define GUARDED(value) if (value)\n"
                             "void Fail(int value) { auto callback = [] { return 1; }; "
                             f"{exit_statement} NotImplemented_nid_no_patch(__func__); done: return; }}\n"
                             "int APS5_VABI sceWrapped(int value) { Fail(value); return value; }\n")
                stub = ("libScopes.prx", nid_names.compute_nid("sceWrapped"))
                self.assertEqual(import_audit.source_stub_classes(source), ({stub: "sceWrapped"}, {stub}))

    def test_guarded_exports_are_partial_and_unconditional_ones_are_stubs(self):
        source = self.work.source
        write_source(source, "libGuard",
                     "void Fail() { NotImplemented_nid_no_patch(__func__); }\n"
                     "void Check(int value) { if (value) NotImplemented_nid_no_patch(__func__); }\n"
                     "int APS5_VABI sceDirect(int value) { NotImplemented_nid_no_patch(__func__); return 0; }\n"
                     "int APS5_VABI sceReturned(int value) { return NotImplemented_nid_no_patch(__func__); }\n"
                     "int APS5_VABI sceWrapped(int value) { value += 1; Fail(); return value; }\n"
                     "int APS5_VABI sceIf(int value) { if (value > 1) NotImplemented_nid_no_patch(__func__); return value; }\n"
                     "int APS5_VABI sceBlock(int value) { if (value) { NotImplemented_nid_no_patch(__func__); } return 0; }\n"
                     "int APS5_VABI sceElse(int value) { if (value) return 1; else Fail(); return 0; }\n"
                     "int APS5_VABI sceGuarded(int value) { Check(value); return value; }\n"
                     "int APS5_VABI sceLoop(int value) { for (int i = 0; i < value; ++i) Fail(); return 0; }\n"
                     "int APS5_VABI sceSwitch(int value) { switch (value) { case 0: return 0; default: Fail(); } return 1; }\n"
                     "int APS5_VABI sceTernary(int value) { return value ? value : NotImplemented_nid_no_patch(__func__); }\n"
                     "int APS5_VABI sceShort(int value) { return value && NotImplemented_nid_no_patch(__func__); }\n"
                     "int APS5_VABI sceLambda(int value) { auto f = [&]() { Fail(); }; return value; }\n"
                     "int APS5_VABI sceMember(int value) { if (value) Fail(); other.Fail(); return value; }\n"
                     "int APS5_VABI sceHost(int value) {\n#if defined(_WIN32)\n    return value;\n#elif defined(__linux__)\n"
                     "    return value + 1;\n#else\n    NotImplemented_nid_no_patch(__func__);\n    return 0;\n#endif\n}\n"
                     "int APS5_VABI sceHostHelper(int value) {\n#ifdef HOST_WITHOUT_IT\n    Fail();\n#endif\n    return value;\n}\n"
                     "#ifdef ONLY_HERE\nint APS5_VABI sceOuter(int value) { NotImplemented_nid_no_patch(__func__); return 0; }\n#endif\n"
                     "int APS5_VABI sceEveryHost(int value) {\n#if defined(_WIN32)\n    NotImplemented_nid_no_patch(__func__);\n#else\n"
                     "    NotImplemented_nid_no_patch(__func__);\n#endif\n    return 0;\n}\n"
                     "int APS5_VABI sceEveryElif(int value) {\n#if defined(HOST_A)\n    Fail();\n#elif defined(HOST_B)\n"
                     "    NotImplemented_nid_no_patch(__func__);\n#else\n    Fail();\n#endif\n    return 0;\n}\n"
                     "int APS5_VABI sceNested(int value) {\n#if defined(HOST_A)\n#ifdef FEATURE\n    return value;\n#else\n    Fail();\n#endif\n"
                     "#else\n    Fail();\n#endif\n    return 0;\n}\n"
                     "void SoftFail(int value) { if (value == 0) return; NotImplemented_nid_no_patch(__func__); }\n"
                     "void HardFail(int value) { if (value == 0) throw std::invalid_argument(\"zero\"); NotImplemented_nid_no_patch(__func__); }\n"
                     "int APS5_VABI sceGuardReturn(int value) { if (value == 0) return 0; NotImplemented_nid_no_patch(__func__); return 1; }\n"
                     "int APS5_VABI sceGuardThrow(int value) { if (value == 0) throw std::invalid_argument(\"zero\"); "
                     "NotImplemented_nid_no_patch(__func__); return 1; }\n"
                     "int APS5_VABI sceGuardBlock(int value) { { if (value == 0) return 0; } Fail(); return 1; }\n"
                     "int APS5_VABI sceGuardGoto(int value) { if (value == 0) goto done; Fail(); done: return 0; }\n"
                     "int APS5_VABI sceGuardHost(int value) {\n#ifdef HOST_A\n    if (value == 0) return 0;\n#endif\n    Fail();\n    return 1;\n}\n"
                     "int APS5_VABI sceSoftHelper(int value) { SoftFail(value); return 0; }\n"
                     "int APS5_VABI sceHardHelper(int value) { HardFail(value); return 0; }\n"
                     "int APS5_VABI scePlainBlock(int value) { { NotImplemented_nid_no_patch(__func__); } return 0; }\n"
                     "int APS5_VABI sceNestedBlock(int value) { value += 1; { { Fail(); } } return value; }\n"
                     "int APS5_VABI sceBlockThenGuard(int value) { { if (value == 0) return 0; NotImplemented_nid_no_patch(__func__); } return 1; }\n")
        write_source(source, "libShared", '#include "prx/libGuard/Export.cpp"\n')
        stubs, partial = import_audit.source_stub_classes(source)
        names = ("sceDirect", "sceReturned", "sceWrapped", "sceIf", "sceBlock", "sceElse", "sceGuarded",
                 "sceLoop", "sceSwitch", "sceTernary", "sceShort", "sceLambda", "sceMember", "sceHost", "sceHostHelper",
                 "sceOuter", "sceEveryHost", "sceEveryElif", "sceNested", "sceGuardReturn", "sceGuardThrow",
                 "sceGuardBlock", "sceGuardGoto", "sceGuardHost", "sceSoftHelper", "sceHardHelper",
                 "scePlainBlock", "sceNestedBlock", "sceBlockThenGuard")
        kinds = {name: "partial" if ("libGuard.prx", nid_names.compute_nid(name)) in partial else "stub" for name in names}
        self.assertEqual({name for name, kind in kinds.items() if kind == "stub"},
                         {"sceDirect", "sceReturned", "sceWrapped", "sceOuter", "sceEveryHost", "sceEveryElif",
                          "sceGuardThrow", "sceHardHelper", "scePlainBlock", "sceNestedBlock"})
        self.assertEqual(set(stubs), {(library, nid_names.compute_nid(name)) for library in ("libGuard.prx", "libShared.prx") for name in names})
        self.assertEqual(partial, {(library, nid_names.compute_nid(name)) for library in ("libGuard.prx", "libShared.prx")
                                   for name, kind in kinds.items() if kind == "partial"})

    def test_many_host_branches_only_fail_when_every_combination_must_be_read(self):
        blocks = "".join(f"#ifdef HOST_{index}\n    value += {index};\n#endif\n" for index in range(9))
        source = self.work.source
        write_source(source, "libHosts",
                     "void Fail() { NotImplemented_nid_no_patch(__func__); }\n"
                     "int APS5_VABI sceStub(int value) { NotImplemented_nid_no_patch(__func__); return 0; }\n"
                     f"int APS5_VABI sceHosts(int value) {{\n{blocks}    return value;\n}}\n"
                     f"int APS5_VABI sceLastHost(int value) {{\n{blocks}#ifdef HOST_LAST\n    Fail();\n#endif\n    return value;\n}}\n"
                     f"int APS5_VABI sceNestedHosts(int value) {{\n#ifdef HOST_OUTER\n{blocks}#else\n    Fail();\n#endif\n    return value;\n}}\n")
        stubs, partial = import_audit.source_stub_classes(source)
        stub, hosts, last, nested = (("libHosts.prx", nid_names.compute_nid(name))
                                     for name in ("sceStub", "sceHosts", "sceLastHost", "sceNestedHosts"))
        self.assertEqual(set(stubs), {stub, last, nested})
        self.assertEqual(partial, {last, nested})
        for every in (f"{blocks}    Fail();\n", f"#ifdef HOST_OUTER\n{blocks}#endif\n    Fail();\n"):
            with self.subTest(every=every):
                write_source(source, "libHosts",
                             "void Fail() { NotImplemented_nid_no_patch(__func__); }\n"
                             f"int APS5_VABI sceEveryHost(int value) {{\n{every}    return value;\n}}\n")
                with self.assertRaisesRegex(import_audit.AuditError, "more than 256 preprocessor branch combinations"):
                    import_audit.source_stub_classes(source)

    def test_unrelated_helper_host_branches_do_not_abort_source_classification(self):
        blocks = "".join(f"#ifdef HOST_{index}\n    value += {index};\n#endif\n" for index in range(10))
        source = self.work.source
        write_source(source, "libHosts",
                     f"int PollDescriptors(int value) {{\n{blocks}    return value;\n}}\n"
                     "int PollAgain(int value) { return PollDescriptors(value); }\n"
                     "void FirstFail() { LastFail(); }\n"
                     "void LastFail() { NotImplemented_nid_no_patch(__func__); }\n"
                     "int APS5_VABI scePoll(int value) { return PollAgain(value); }\n"
                     "int APS5_VABI sceStub(int value) { FirstFail(); return value; }\n"
                     "int APS5_VABI scePartial(int value) { if (value) FirstFail(); return value; }\n")
        stubs, partial = import_audit.source_stub_classes(source)
        stub = ("libHosts.prx", nid_names.compute_nid("sceStub"))
        guarded = ("libHosts.prx", nid_names.compute_nid("scePartial"))
        self.assertEqual(set(stubs), {stub, guarded})
        self.assertEqual(partial, {guarded})

    def test_guarded_stub_helper_host_branches_do_not_abort_source_classification(self):
        blocks = "".join(f"#ifdef HOST_{index}\n    value += {index};\n#endif\n" for index in range(9))
        source = self.work.source
        write_source(source, "libHosts",
                     "void Fail() { NotImplemented_nid_no_patch(__func__); }\n"
                     "int Count(int value) { return value; }\n"
                     f"int PollDescriptors(int value) {{\n    if (value < 0) NotImplemented_nid_no_patch(\"poll\");\n{blocks}    return Count(value);\n}}\n"
                     "int APS5_VABI scePoll(int value) { return PollDescriptors(value); }\n"
                     "int APS5_VABI sceStub(int value) { Fail(); return value; }\n")
        stubs, partial = import_audit.source_stub_classes(source)
        poll, stub = (("libHosts.prx", nid_names.compute_nid(name)) for name in ("scePoll", "sceStub"))
        self.assertEqual(set(stubs), {poll, stub})
        self.assertEqual(partial, {poll})

    def test_unmatched_if_in_a_later_helper_overload_still_fails(self):
        source = self.work.source
        write_source(source, "libHosts",
                     "int Count(int value) { return value; }\n"
                     "int PollDescriptors(int value) {\n    if (value < 0) NotImplemented_nid_no_patch(\"poll\");\n    return Count(value);\n}\n"
                     "int PollDescriptors(long value) {\n#ifdef HOST_A\n    NotImplemented_nid_no_patch(\"poll\");\n    return Count(value);\n}\n"
                     "int APS5_VABI scePoll(int value) { return PollDescriptors(value); }\n")
        with self.assertRaisesRegex(import_audit.AuditError, "#if without a matching #endif"):
            import_audit.source_stub_classes(source)

    def test_relevant_helper_at_the_variant_limit_remains_a_stub(self):
        blocks = "".join(f"#ifdef HOST_{index}\n    value += {index};\n#endif\n" for index in range(8))
        source = self.work.source
        write_source(source, "libHosts",
                     f"void Fail(int value) {{\n{blocks}    NotImplemented_nid_no_patch(__func__);\n}}\n"
                     "int APS5_VABI sceStub(int value) { Fail(value); return value; }\n")
        stub = ("libHosts.prx", nid_names.compute_nid("sceStub"))
        self.assertEqual(import_audit.source_stub_classes(source), ({stub: "sceStub"}, set()))

    def test_relevant_helper_host_branches_keep_the_variant_limit(self):
        blocks = "".join(f"#ifdef HOST_{index}\n    value += {index};\n#endif\n" for index in range(9))
        source = self.work.source
        write_source(source, "libHosts",
                     f"void LastFail(int value) {{\n{blocks}    NotImplemented_nid_no_patch(__func__);\n}}\n"
                     "void FirstFail(int value) { LastFail(value); }\n"
                     "int APS5_VABI sceStub(int value) { FirstFail(value); return value; }\n")
        with self.assertRaisesRegex(import_audit.AuditError, "more than 256 preprocessor branch combinations"):
            import_audit.source_stub_classes(source)

    def test_partial_import_is_its_own_class(self):
        direct, guarded = nid_names.compute_nid("sceDirect"), nid_names.compute_nid("sceGuarded")
        stubs = {("libA.prx", direct): "sceDirect", ("libA.prx", guarded): "sceGuarded", ("libB.prx", guarded): "sceGuarded"}
        partial = {("libB.prx", guarded)}
        exports = {direct: ["libA.prx"], guarded: ["libA.prx", "libB.prx"]}
        imports = [(direct, "libA.prx", False), (guarded, "libA.prx", False), (guarded, "libA.prx", False)]
        records, _ = import_audit.audit(imports, exports, stubs, {"libA.prx", "libB.prx"}, set(), partial=partial)
        self.assertEqual({record["nid"]: (record["class"], record["name"]) for record in records},
                         {direct: ("stub", "sceDirect"), guarded: ("partial", "sceGuarded")})
        summary = import_audit.summarize(records, 3, {})
        self.assertEqual(summary["references_by_class"], {"implemented": 0, "partial": 2, "stub": 1, "absent": 0, "module": 0})
        text = import_audit.render(summary, records, {}, [])
        self.assertIn("Stub: exported but throws when called (1)", text)
        self.assertIn("Partial: exported, throws only for inputs whose behaviour is unknown (1)", text)

    def test_shared_source_cycle_fails(self):
        source = self.work.source
        for library, owner in (("libA", "libB"), ("libB", "libA")):
            shared = source / library
            shared.mkdir()
            (shared / "CMakeLists.txt").write_text(f'include(${{CMAKE_CURRENT_SOURCE_DIR}}/../{owner}/OwnerLibrary.cmake)\n')
        with self.assertRaisesRegex(import_audit.AuditError, "shared source cycle.*libA.*libB"):
            import_audit.source_stubs(source)

    def test_multiple_aliases_of_one_function_keep_the_same_classification(self):
        aliases = 'APS5_EXPORT("AAAAAAAAAAA", sceExample);\nAPS5_EXPORT("BBBBBBBBBBB", sceExample);\n'
        for body, classification in ((STUB_SOURCE, "stub"), (DONE_SOURCE, "implemented")):
            with self.subTest(classification=classification):
                write_source(self.work.source, "libSceExample", aliases + body.format(name="sceExample"))
                stubs = import_audit.source_stubs(self.work.source)
                records, _ = import_audit.audit(
                    [(nid, "libSceExample.prx", False) for nid in ("AAAAAAAAAAA", "BBBBBBBBBBB")],
                    {nid: ["libSceExample.prx"] for nid in ("AAAAAAAAAAA", "BBBBBBBBBBB")}, stubs,
                    {"libSceExample.prx"}, set())
                self.assertEqual([record["class"] for record in records], [classification, classification])


    def test_formatted_export_aliases_remain_stubs(self):
        work = self.work
        nid = "AAAAAAAAAAA"
        (work.libs / "libSceAlias.prx").write_bytes(exporting(nid))
        registry = work.root / "game.json"
        result = work.root / "audit.json"
        write_registry(registry, [(nid, "libSceAlias.prx")])
        aliases = [
            'APS5_EXPORT (\n "AAAAAAAAAAA",\n NAME\n);\n',
            'APS5_EXPORT(/* nid */ "AAAAAAAAAAA", /* name */ NAME);\n',
            'APS5_EX\\\nPORT("AAAAAAAAAAA", NAME);\n',
        ]
        for name in ("sceAliasUnknown", "sceAliasedCall", "sceAliasedCall_nid_no_patch"):
            for alias in aliases:
                with self.subTest(name=name, alias=alias):
                    write_source(work.source, "libSceAlias", alias.replace("NAME", name) + STUB_SOURCE.format(name=name))
                    code, _, err = work.run(registry, "--json", str(result))
                    self.assertEqual((code, err), (0, ""))
                    record, = json.loads(result.read_text())["imports"]
                    self.assertEqual((record["class"], record["name"]), ("stub", name))

    def test_comments_and_literals_do_not_override_export_aliases(self):
        work = self.work
        nid, name = "AAAAAAAAAAA", "sceAliasUnknown"
        (work.libs / "libSceAlias.prx").write_bytes(exporting(nid))
        registry = work.root / "game.json"
        result = work.root / "audit.json"
        write_registry(registry, [(nid, "libSceAlias.prx")])
        source = 'APS5_EXPORT("AAAAAAAAAAA", sceAliasUnknown);\n' + STUB_SOURCE.format(name=name)
        decoys = [
            '// APS5_EXPORT("BBBBBBBBBBB", sceAliasUnknown);\n',
            '/* APS5_EXPORT("BBBBBBBBBBB", sceAliasUnknown); */\n',
            'auto example = R"text(APS5_EXPORT("BBBBBBBBBBB", sceAliasUnknown);)text";\n',
        ]
        for decoy in decoys:
            with self.subTest(decoy=decoy):
                write_source(work.source, "libSceAlias", source + decoy)
                code, _, err = work.run(registry, "--json", str(result))
                self.assertEqual((code, err), (0, ""))
                record, = json.loads(result.read_text())["imports"]
                self.assertEqual((record["class"], record["name"]), ("stub", name))

    @unittest.skipUnless((import_audit.ROOT / ".git").exists(), "needs a git checkout")
    def test_json_is_stamped_with_the_source_commit(self):
        work = self.work
        import_audit.subprocess.run(["git", "-C", str(work.source), "init", "-q"], check=True)
        import_audit.subprocess.run(["git", "-C", str(work.source), "-c", "user.name=Audit test", "-c", "user.email=audit@example.invalid", "commit", "--allow-empty", "-qm", "Source stamp fixture"], check=True)
        commit, dirty = import_audit.git_stamp(work.source)
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "game.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        result = work.root / "stamped.json"
        work.run(registry, "--json", str(result))
        data = json.loads(result.read_text())
        self.assertRegex(data["source_commit"], r"^[0-9a-f]{40}$")
        self.assertEqual((data["source_commit"], data["source_dirty"]), (commit, dirty))
        self.assertEqual(data["registries"], [str(registry)])

    def test_nid_anchor_matches_the_known_pair(self):
        self.assertEqual(nid_names.compute_nid(MESSAGE_NAME), MESSAGE_NID)

    def test_unsupported_elf_versions_preserve_the_audit_report(self):
        work = self.work
        registry, result = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        library = work.libs / "libSceA.prx"
        images = (exporting("AAAAAAAAAAA"),
                  build_sectionless_elf([("AAAAAAAAAAA", 1, GLOBAL_FUNCTION)]),
                  build_sectionless_elf([("AAAAAAAAAAA", 1, GLOBAL_FUNCTION)], gnu_hash=True))
        previous = b'{"previous":"complete report"}\n'
        for index, valid in enumerate(images):
            for offset, layout in ((6, "<B"), (20, "<I")):
                for version in (0, 2):
                    with self.subTest(image=index, offset=offset, version=version):
                        image = bytearray(valid)
                        struct.pack_into(layout, image, offset, version)
                        library.write_bytes(image)
                        result.write_bytes(previous)
                        code, out, err = work.run(registry, "--json", str(result))
                        self.assertEqual((code, out), (2, ""))
                        self.assertIn("ELF version", err)
                        self.assertIn(str(library), err)
                        self.assertEqual(result.read_bytes(), previous)

    def test_elf_reader(self):
        image = build_elf([("one", 1, GLOBAL_FUNCTION), ("weak", 1, 0x22), ("undefined", 0, GLOBAL_FUNCTION), ("local", 1, LOCAL_FUNCTION)])
        path = Path("lib.prx")
        self.assertEqual(import_audit.elf_exports(path, image), {"one", "weak"})
        self.assertEqual(import_audit.elf_exports(path, exporting()), set())
        for cut in (10, 64, len(image) - 5):
            with self.assertRaisesRegex(import_audit.AuditError, "lib.prx"):
                import_audit.elf_exports(path, image[:cut])

    def test_elf_imports_reader(self):
        image = build_elf([("one", 1, GLOBAL_FUNCTION), ("two", 0, GLOBAL_FUNCTION), ("three", 0, 0x22)], ["libc.prx", "libSceZip.prx"])
        path = Path("mod.prx")
        self.assertEqual(import_audit.elf_imports(path, image), ({"two": False, "three": True}, {"libc.prx", "libSceZip.prx"}))
        self.assertEqual(import_audit.elf_imports(path, exporting()), ({}, set()))
        for cut in (10, 64, len(image) - 5):
            with self.assertRaisesRegex(import_audit.AuditError, "mod.prx"):
                import_audit.elf_imports(path, image[:cut])

    def test_elf_dynamic_symbol_table_rejects_ranges_outside_file(self):
        image = exporting("alpha")
        for offset, size in ((len(image) + 1, 0), (2**64 - 1, 0), (len(image) - 23, 24), (len(image), 24), (len(image) + 1, 24)):
            with self.subTest(offset=offset, size=size):
                with self.assertRaisesRegex(import_audit.AuditError, r"lib.prx: .*outside the file"):
                    import_audit.elf_exports(Path("lib.prx"), with_elf_symbol_table_range(image, offset, size))

    def test_elf_dynamic_symbol_table_accepts_ranges_ending_at_eof(self):
        image = exporting("alpha")
        self.assertEqual(import_audit.elf_exports(Path("lib.prx"), with_elf_symbol_table_range(image, len(image), 0)), set())
        table_offset = struct.unpack_from("<Q", image, struct.unpack_from("<Q", image, 40)[0] + 64 + 24)[0]
        table = image[table_offset:table_offset + 48]
        relocated = with_elf_symbol_table_range(image + table, len(image), len(table))
        self.assertEqual(import_audit.elf_exports(Path("lib.prx"), relocated), {"alpha"})

    def test_invalid_elf_dynamic_symbol_table_exits_two(self):
        work = self.work
        library = work.libs / "libSceA.prx"
        image = exporting("AAAAAAAAAAA")
        library.write_bytes(with_elf_symbol_table_range(image, len(image) + 1, 0))
        registry = work.root / "game.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        result = work.root / "audit.json"
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, out), (2, ""))
        self.assertIn(f"FAIL: {library}: dynamic symbol table", err)
        self.assertIn("outside the file", err)
        self.assertFalse(result.exists())

    def test_pe_reader(self):
        path = Path("lib.prx")
        self.assertEqual(import_audit.pe_exports(path, build_pe(["alpha", "beta"])), {"alpha", "beta"})
        self.assertEqual(import_audit.pe_exports(path, build_pe([])), set())
        image = build_pe(["alpha"])
        for cut in (0x3c, 0x60, 0x210):
            with self.assertRaisesRegex(import_audit.AuditError, "lib.prx"):
                import_audit.pe_exports(path, image[:cut])

    def test_pe_without_an_export_directory_has_no_exports(self):
        for magic, directory in ((0x10b, 96), (0x20b, 112)):
            image = bytearray(build_pe([]))
            struct.pack_into("<H", image, 0x58, magic)
            struct.pack_into("<I", image, 0x58 + directory - 4, 16)
            struct.pack_into("<II", image, 0x58 + directory, 0, 0)
            with self.subTest(magic=magic):
                self.assertEqual(import_audit.read_exports(Path("empty.prx"), image), set())

    def test_pe_missing_export_directory_does_not_hide_malformed_tables(self):
        for magic, directory in ((0x10b, 96), (0x20b, 112)):
            for rva, size in ((0, 40), (0x1000, 0), (0x1000, 39), (0xffffff, 40)):
                image = bytearray(build_pe([]))
                struct.pack_into("<H", image, 0x58, magic)
                struct.pack_into("<I", image, 0x58 + directory - 4, 16)
                struct.pack_into("<II", image, 0x58 + directory, rva, size)
                with self.subTest(magic=magic, rva=rva, size=size):
                    with self.assertRaises(import_audit.AuditError):
                        import_audit.read_exports(Path("malformed.prx"), image)

    def test_audit_accepts_pe_libraries_and_modules_without_export_directories(self):
        work = self.work
        image = bytearray(build_pe_with_imports(["KERNEL32.dll"]))
        struct.pack_into("<II", image, 0x58 + 112, 0, 0)
        (work.libs / "empty.prx").write_bytes(image)
        (work.modules / "module.prx.guest.prx").write_bytes(image)
        registry, report = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [])
        code, out, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (0, ""), out)
        data = json.loads(report.read_text(encoding="utf-8"))
        self.assertEqual(data["references"], 0)
        self.assertEqual(data["missing_libraries"], {})
        self.assertEqual(data["missing_host_dependencies"], [])
        write_registry(registry, [("AAAAAAAAAAA", "empty.prx")])
        code, out, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (1, ""), out)
        data = json.loads(report.read_text(encoding="utf-8"))
        self.assertEqual(data["imports"][0]["class"], "absent")
        self.assertEqual(data["imports"][0]["providers"], [])
        self.assertEqual(data["stops"][0]["nid"], "AAAAAAAAAAA")

    def test_exportless_pe_library_still_reports_missing_host_dependencies(self):
        work = self.work
        image = bytearray(build_pe_with_imports(["libSceMissing.prx"]))
        struct.pack_into("<II", image, 0x58 + 112, 0, 0)
        (work.libs / "empty.prx").write_bytes(image)
        registry, report = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [])
        code, out, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (1, ""), out)
        self.assertEqual(json.loads(report.read_text(encoding="utf-8"))["missing_host_dependencies"], [
            {"importer": "empty.prx", "chain": ["empty.prx", "libSceMissing.prx"]},
        ])

    def test_pe_ignores_bytes_after_the_declared_directory_count(self):
        for magic, directory in ((0x10b, 96), (0x20b, 112)):
            for size in (directory, directory + 7, directory + 128):
                image = with_pe_optional_header(build_pe(["alpha"]), magic, size, 0)
                for reader in (import_audit.read_exports, import_audit.read_host_imports):
                    with self.subTest(magic=magic, size=size, reader=reader.__name__):
                        self.assertEqual(reader(Path("lib.prx"), image), set())

    def test_pe_without_data_directories_reports_absent_imports(self):
        work = self.work
        registry, report = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [("AAAAAAAAAAA", "empty.prx")])
        for magic, size in ((0x10b, 96), (0x10b, 224), (0x20b, 112), (0x20b, 240)):
            with self.subTest(magic=magic, size=size):
                image = with_pe_optional_header(build_pe(["AAAAAAAAAAA"]), magic, size, 0)
                (work.libs / "empty.prx").write_bytes(image)
                (work.modules / "module.prx.guest.prx").write_bytes(image)
                code, out, err = work.run(registry, "--json", str(report))
                self.assertEqual((code, err), (1, ""), out)
                data = json.loads(report.read_text(encoding="utf-8"))
                self.assertEqual(data["missing_libraries"], {})
                self.assertEqual(data["missing_host_dependencies"], [])
                self.assertEqual(data["imports"][0]["class"], "absent")
                self.assertEqual(data["imports"][0]["providers"], [])
                self.assertEqual(data["stops"][0]["nid"], "AAAAAAAAAAA")

    def test_pe_requires_the_complete_fixed_optional_header(self):
        for magic, directory in ((0x10b, 96), (0x20b, 112)):
            image = with_pe_optional_header(build_pe(["alpha"]), magic, directory - 1, 0)
            for reader in (import_audit.read_exports, import_audit.read_host_imports):
                with self.subTest(magic=magic, reader=reader.__name__):
                    with self.assertRaisesRegex(import_audit.AuditError, "optional header"):
                        reader(Path("lib.prx"), image)

    def test_pe_data_directories_must_fit_inside_optional_header(self):
        for magic, directory in ((0x10b, 96), (0x20b, 112)):
            for size, count in ((directory, 1), (directory + 7, 1),
                                (directory + 8, 2), (directory + 15, 2),
                                (directory + 128, 17), (directory + 8, 0xffffffff)):
                image = with_pe_optional_header(build_pe(["alpha"]), magic, size, count)
                for reader in (import_audit.pe_exports, import_audit.pe_imports):
                    with self.subTest(magic=magic, size=size, count=count, reader=reader.__name__):
                        with self.assertRaisesRegex(import_audit.AuditError, "data directory count.*optional header"):
                            reader(Path("lib.prx"), image)

    def test_pe_variable_optional_headers_keep_declared_directories(self):
        for magic, directory in ((0x10b, 96), (0x20b, 112)):
            for size, count in ((directory + 8, 1), (directory + 15, 1),
                                (directory + 16, 2), (directory + 128, 16)):
                with self.subTest(magic=magic, size=size, count=count):
                    image = with_pe_optional_header(build_pe(["alpha"]), magic, size, count)
                    self.assertEqual(import_audit.pe_exports(Path("lib.prx"), image), {"alpha"})
                    self.assertEqual(import_audit.pe_imports(Path("lib.prx"), image), set())

    def test_invalid_pe_directory_count_preserves_audit_report(self):
        work = self.work
        registry, result = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        library = work.libs / "libSceA.prx"
        previous = b'{"previous":"complete report"}\n'
        for magic, size in ((0x10b, 224), (0x20b, 240)):
            with self.subTest(magic=magic):
                library.write_bytes(with_pe_optional_header(build_pe(["AAAAAAAAAAA"]), magic, size, 17))
                result.write_bytes(previous)
                code, out, err = work.run(registry, "--json", str(result))
                self.assertEqual((code, out), (2, ""))
                self.assertIn("data directory count", err)
                self.assertIn(str(library), err)
                self.assertEqual(result.read_bytes(), previous)

    def test_pe_null_export_address_is_not_an_export(self):
        image = bytearray(build_pe(["alpha"]))
        struct.pack_into("<I", image, 0x200 + 40, 0)
        self.assertEqual(import_audit.pe_exports(Path("lib.prx"), image), set())

    def test_pe_export_ordinal_must_index_the_address_table(self):
        image = bytearray(build_pe(["alpha"]))
        struct.pack_into("<H", image, 0x200 + 48, 1)
        with self.assertRaises(import_audit.AuditError):
            import_audit.pe_exports(Path("lib.prx"), image)

    def test_pe_export_name_cannot_terminate_in_unmapped_overlay(self):
        image = bytearray(build_pe(["alpha"]))
        image[0x200 + 55] = ord("x")
        image[0x238:] = b"y" * (len(image) - 0x238)
        image += b"\0"
        with self.assertRaises(import_audit.AuditError):
            import_audit.pe_exports(Path("lib.prx"), image)

    def test_pe_exports_can_reside_in_headers(self):
        image = bytearray(build_pe(["alpha"]))
        raw = bytes(image[0x200:0x238])
        image[0x200:0x200] = bytes(0x200)
        image[0x200:0x238] = raw
        struct.pack_into("<I", image, 0x58 + 60, 0x400)
        struct.pack_into("<I", image, 0x58 + 112, 0x200)
        struct.pack_into("<III", image, 0x200 + 28, 0x228, 0x22c, 0x230)
        struct.pack_into("<I", image, 0x22c, 0x232)
        struct.pack_into("<I", image, 0x58 + 240 + 20, 0x400)
        struct.pack_into("<I", image, 0x58 + 280 + 20, 0x438)
        self.assertEqual(import_audit.pe_exports(Path("lib.prx"), image), {"alpha"})

    def test_pe_metadata_rejects_overlapping_mappings_in_either_order(self):
        for first in (False, True):
            for address, raw_size in ((0x1000, 16), (0x1010, 16), (0x102a, 16), (0x1000, 0)):
                with self.subTest(first=first, address=address, raw_size=raw_size):
                    image = with_pe_alias_section(build_pe(["alpha"]), address, raw_size=raw_size, first=first)
                    with self.assertRaisesRegex(import_audit.AuditError, "overlapping PE"):
                        import_audit.pe_exports(Path("lib.prx"), image)
        image = with_pe_alias_section(build_pe(["alpha"]), 0x180)
        reader, _, _ = import_audit.pe_headers(Path("headers.prx"), image)
        with self.assertRaisesRegex(import_audit.AuditError, "overlapping PE"):
            reader(0x180, 1)

    def test_pe_string_reads_stop_before_overlap_but_keep_unrelated_mappings(self):
        image = with_pe_alias_section(build_pe(["alpha"]), 0x1034)
        with self.assertRaises(import_audit.AuditError):
            import_audit.pe_exports(Path("lib.prx"), image)
        for address in (0x1038, 0x1800):
            with self.subTest(address=address):
                image = with_pe_alias_section(build_pe(["alpha"]), address)
                self.assertEqual(import_audit.pe_exports(Path("lib.prx"), image), {"alpha"})
        for address in (0x1010, 0x1034):
            with self.subTest(zero_extent=address):
                image = with_pe_alias_section(build_pe(["alpha"]), address, size=0, raw_size=0)
                self.assertEqual(import_audit.pe_exports(Path("lib.prx"), image), {"alpha"})
        image = with_pe_alias_section(build_pe(["alpha"]), 0x1030)
        reader, _, _ = import_audit.pe_headers(Path("lib.prx"), image)
        self.assertEqual(reader(0x1028, 8)[0], 0x228)
        with self.assertRaisesRegex(import_audit.AuditError, "crosses overlapping PE"):
            reader(0x1028, 9)

    def test_ambiguous_pe_audit_preserves_previous_json_report(self):
        work = self.work
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        library = work.libs / "libExample.prx"
        write_registry(registry, [("AAAAAAAAAAA", "libExample.prx")])
        for first in (False, True):
            with self.subTest(first=first):
                library.write_bytes(with_pe_alias_section(build_pe(["AAAAAAAAAAA"]), 0x1000, first=first))
                report.write_bytes(b"previous audit")
                code, output, errors = work.run(registry, "--json", str(report))
                self.assertEqual((code, output), (2, ""))
                self.assertIn("overlapping PE", errors)
                self.assertIn(str(library), errors)
                self.assertNotIn("Traceback", errors)
                self.assertEqual(report.read_bytes(), b"previous audit")

    def test_elf_extended_section_count_keeps_exports(self):
        image = bytearray(exporting("alpha"))
        section_offset = struct.unpack_from("<Q", image, 40)[0]
        image.extend(bytes((0xff00 - 3) * 64))
        struct.pack_into("<H", image, 60, 0)
        struct.pack_into("<Q", image, section_offset + 32, 0xff00)
        self.assertEqual(import_audit.elf_exports(Path("lib.prx"), image), {"alpha"})

    def test_elf_extended_undefined_index_is_not_an_export(self):
        image = bytearray(exporting("alpha"))
        section_offset = struct.unpack_from("<Q", image, 40)[0]
        symbol_offset = struct.unpack_from("<Q", image, section_offset + 64 + 24)[0]
        index_offset = len(image) + 64
        image.extend(struct.pack("<IIQQQQIIQQ", 0, 18, 0, 0, index_offset, 8, 1, 0, 4, 4))
        image.extend(struct.pack("<II", 0, 0))
        struct.pack_into("<H", image, 60, 4)
        struct.pack_into("<H", image, symbol_offset + 24 + 6, 0xffff)
        self.assertEqual(import_audit.elf_exports(Path("lib.prx"), image), set())
        struct.pack_into("<I", image, index_offset + 4, 1)
        self.assertEqual(import_audit.elf_exports(Path("lib.prx"), image), {"alpha"})

    def test_pe_export_aliases_share_an_address(self):
        image = bytearray(build_pe(["alpha", "beta"]))
        struct.pack_into("<H", image, 0x200 + 56 + 2, 0)
        self.assertEqual(import_audit.pe_exports(Path("lib.prx"), image), {"alpha", "beta"})

    def test_elf_dynamic_tables_require_dt_null(self):
        sectionless = bytearray(build_sectionless_elf(
            [("alpha", 0, GLOBAL_FUNCTION)], ["libc.prx"]))
        phoff = struct.unpack_from("<Q", sectionless, 32)[0]
        phnum = struct.unpack_from("<H", sectionless, 56)[0]
        dynamic = next(struct.unpack_from("<IIQQQQQQ", sectionless, phoff + index * 56)
                       for index in range(phnum)
                       if struct.unpack_from("<IIQQQQQQ", sectionless, phoff + index * 56)[0] == 2)
        struct.pack_into("<qQ", sectionless, dynamic[2] + dynamic[5] - 16, 0x70000000, 0)
        with self.assertRaisesRegex(import_audit.AuditError, "not terminated by DT_NULL"):
            import_audit.elf_program_dynamic_symbols(Path("sectionless.prx"), sectionless)

        work = self.work
        (work.libs / "libc.prx").write_bytes(build_elf([("alpha", 1, GLOBAL_FUNCTION)]))
        (work.modules / "module.prx").write_bytes(sectionless)
        registry = work.root / "malformed.registry.json"
        report = work.root / "malformed.json"
        write_registry(registry, [])
        code, _, error = work.run(registry, "--json", str(report))
        self.assertEqual(code, 2)
        self.assertIn("not terminated by DT_NULL", error)
        self.assertFalse(report.exists())

        sectioned = bytearray(build_elf(
            [("alpha", 0, GLOBAL_FUNCTION)], ["libc.prx"]))
        shoff = struct.unpack_from("<Q", sectioned, 40)[0]
        shnum = struct.unpack_from("<H", sectioned, 60)[0]
        dynamic = next(struct.unpack_from("<IIQQQQIIQQ", sectioned, shoff + index * 64)
                       for index in range(shnum)
                       if struct.unpack_from("<IIQQQQIIQQ", sectioned, shoff + index * 64)[1] == 6)
        struct.pack_into("<qQ", sectioned, dynamic[4] + dynamic[5] - 16, 0x70000000, 0)
        with self.assertRaisesRegex(import_audit.AuditError, "not terminated by DT_NULL"):
            import_audit.elf_imports(Path("sectioned.prx"), sectioned)

    def test_sectionless_dynamic_padding_after_dt_null_is_ignored(self):
        image = bytearray(build_sectionless_elf(
            [("alpha", 0, GLOBAL_FUNCTION)], ["libc.prx"]))
        phoff = struct.unpack_from("<Q", image, 32)[0]
        phnum = struct.unpack_from("<H", image, 56)[0]
        headers = [struct.unpack_from("<IIQQQQQQ", image, phoff + index * 56)
                   for index in range(phnum)]
        dynamic = next(header for header in headers if header[0] == 2)
        image.extend(struct.pack("<qQ", 1, 0xFFFFFFFF))
        for index, header in enumerate(headers):
            if header[0] == 2 or header[0] == 1:
                updated = list(header)
                updated[5] += 16
                updated[6] += 16
                struct.pack_into("<IIQQQQQQ", image, phoff + index * 56, *updated)
        self.assertEqual(import_audit.elf_program_dynamic_symbols(Path("padded.prx"), image),
                         ({"alpha": False}, set(), {"libc.prx"}))

    def test_sectionless_dynamic_segment_size_is_bounded_by_dt_null_not_by_16(self):
        original = build_sectionless_elf([("alpha", 0, GLOBAL_FUNCTION)], ["libc.prx"])
        _, size_field = elf_dynamic_range_fields(original)
        size = struct.unpack_from("<Q", original, size_field)[0]
        extended = bytearray(original + bytes(8))
        struct.pack_into("<QQ", extended, size_field, size + 8, size + 8)
        self.assertEqual(import_audit.elf_program_dynamic_symbols(Path("extended.prx"), extended),
                         ({"alpha": False}, set(), {"libc.prx"}))
        cut = bytearray(original)
        struct.pack_into("<QQ", cut, size_field, size - 8, size - 8)
        with self.assertRaisesRegex(import_audit.AuditError, "not terminated by DT_NULL"):
            import_audit.elf_program_dynamic_symbols(Path("cut.prx"), cut)

    def test_dynamic_tables_can_span_contiguous_load_segments(self):
        original = build_sectionless_elf([("required", 0, GLOBAL_FUNCTION), ("provided", 1, GLOBAL_FUNCTION)], ["libc.prx"])
        dynamic = struct.unpack_from("<IIQQQQQQ", original, 120)
        tags = dict(struct.unpack_from("<qQ", original, offset) for offset in range(dynamic[2], dynamic[2] + dynamic[5], 16))
        expected = import_audit.elf_program_dynamic_symbols(Path("control.prx"), original)
        for cut in (tags[5] - 0x400000 + 5, tags[6] - 0x400000 + 25, tags[4] - 0x400000 + 5):
            for gap, mapping in ((0, 0), (1, 0), (0, 1)):
                with self.subTest(cut=cut, gap=gap, mapping=mapping):
                    image = bytearray(original)
                    table = len(image)
                    headers = ((1, 4, 0, 0x400000, 0x400000, cut, cut, 1),
                               (1, 6, cut + mapping, 0x400000 + cut + gap, 0, len(original) - cut, len(original) - cut, 1), dynamic)
                    image.extend(b"".join(struct.pack("<IIQQQQQQ", *header) for header in headers))
                    struct.pack_into("<Q", image, 32, table)
                    struct.pack_into("<H", image, 56, 3)
                    if gap or mapping:
                        with self.assertRaises(import_audit.AuditError):
                            import_audit.elf_program_dynamic_symbols(Path("gap.prx"), image)
                    else:
                        self.assertEqual(import_audit.elf_program_dynamic_symbols(Path("split.prx"), image), expected)

    def test_sectionless_elf_rejects_load_segment_smaller_than_file_size(self):
        symbols = [("alpha", 0, GLOBAL_FUNCTION), ("beta", 1, GLOBAL_FUNCTION)]
        needed = ["libc.prx"]
        image = bytearray(build_sectionless_elf(symbols, needed))
        phoff = struct.unpack_from("<Q", image, 32)[0]
        filesz = struct.unpack_from("<Q", image, phoff + 32)[0]
        for memsz in (filesz - 1, 0, 1):
            with self.subTest(memsz=memsz):
                modified = bytearray(image)
                struct.pack_into("<Q", modified, phoff + 40, memsz)
                path = Path("memsz.prx")
                with self.assertRaises(import_audit.AuditError):
                    import_audit.read_exports(path, bytes(modified))
                with self.assertRaises(import_audit.AuditError):
                    import_audit.read_host_imports(path, bytes(modified))
                with self.assertRaises(import_audit.AuditError):
                    import_audit.elf_imports(path, bytes(modified))

        work = self.work
        (work.libs / "libc.prx").write_bytes(build_sectionless_elf([], []))
        truncated = bytearray(image)
        struct.pack_into("<Q", truncated, phoff + 40, 0)
        (work.modules / "test_memsz.prx").write_bytes(truncated)
        registry = work.root / "game.json"
        write_registry(registry, [("alpha", "test_memsz.prx")])
        result = work.root / "audit.json"
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, out), (2, ""))
        self.assertFalse(result.exists())

        for memsz in (filesz, filesz + 0x1000):
            with self.subTest(control_memsz=memsz):
                control = bytearray(image)
                struct.pack_into("<Q", control, phoff + 40, memsz)
                path = Path("control.prx")
                self.assertEqual(import_audit.read_exports(path, bytes(control)), {"beta"})
                self.assertEqual(import_audit.read_host_imports(path, bytes(control)), {"libc.prx"})
                self.assertEqual(import_audit.elf_imports(path, bytes(control)), ({"alpha": False}, {"libc.prx"}))

        phnum = struct.unpack_from("<H", image, 56)[0]
        headers = [struct.unpack_from("<IIQQQQQQ", image, phoff + i * 56) for i in range(phnum)]
        for zero_offset in (0, len(image) + 0x1000):
            with self.subTest(zero_offset=zero_offset):
                zero_load = bytearray(image)
                zero_headers = list(headers)
                zero_headers.append((1, 4, zero_offset, 0x500000, 0x500000, 0, 0x1000, 0x1000))
                table_offset = len(zero_load)
                zero_load.extend(b"".join(struct.pack("<IIQQQQQQ", *h) for h in zero_headers))
                struct.pack_into("<Q", zero_load, 32, table_offset)
                struct.pack_into("<H", zero_load, 56, len(zero_headers))
                path = Path("zero.prx")
                self.assertEqual(import_audit.read_exports(path, bytes(zero_load)), {"beta"})
                self.assertEqual(import_audit.read_host_imports(path, bytes(zero_load)), {"libc.prx"})
                self.assertEqual(import_audit.elf_imports(path, bytes(zero_load)), ({"alpha": False}, {"libc.prx"}))

        null_load = bytearray(image)
        null_headers = list(headers)
        null_headers.append((0, 0xDEADBEEF, 0xFFFFFFFF, 0xBAADF00D, 0xCAFEBABE, 0x10000, 0x10, 0x1000))
        table_offset = len(null_load)
        null_load.extend(b"".join(struct.pack("<IIQQQQQQ", *h) for h in null_headers))
        struct.pack_into("<Q", null_load, 32, table_offset)
        struct.pack_into("<H", null_load, 56, len(null_headers))
        path = Path("null.prx")
        self.assertEqual(import_audit.read_exports(path, bytes(null_load)), {"beta"})
        self.assertEqual(import_audit.read_host_imports(path, bytes(null_load)), {"libc.prx"})
        self.assertEqual(import_audit.elf_imports(path, bytes(null_load)), ({"alpha": False}, {"libc.prx"}))

    def test_sectionless_elf_rejects_load_segment_outside_file(self):
        symbols = [("alpha", 0, GLOBAL_FUNCTION), ("beta", 1, GLOBAL_FUNCTION)]
        needed = ["libc.prx"]
        image = bytearray(build_sectionless_elf(symbols, needed))
        phoff = struct.unpack_from("<Q", image, 32)[0]
        phnum = struct.unpack_from("<H", image, 56)[0]
        headers = [struct.unpack_from("<IIQQQQQQ", image, phoff + i * 56) for i in range(phnum)]
        headers.append((1, 5, len(image) + 0x1000, 0x600000, 0x600000, 0x100, 0x100, 0x1000))
        table_offset = len(image)
        image.extend(b"".join(struct.pack("<IIQQQQQQ", *h) for h in headers))
        struct.pack_into("<Q", image, 32, table_offset)
        struct.pack_into("<H", image, 56, len(headers))
        path = Path("outside.prx")
        with self.assertRaises(import_audit.AuditError):
            import_audit.read_exports(path, bytes(image))
        with self.assertRaises(import_audit.AuditError):
            import_audit.read_host_imports(path, bytes(image))
        with self.assertRaises(import_audit.AuditError):
            import_audit.elf_imports(path, bytes(image))

        work = self.work
        (work.libs / "libc.prx").write_bytes(build_sectionless_elf([], []))
        (work.modules / "test_outside.prx").write_bytes(image)
        registry = work.root / "game.json"
        write_registry(registry, [("alpha", "test_outside.prx")])
        result = work.root / "audit.json"
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, out), (2, ""))
        self.assertFalse(result.exists())

    def test_module_dependencies_stop_at_dynamic_terminator(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(exporting())
        image = bytearray(build_elf([], ["libc.prx", "libSceGhost.prx"]))
        sections = struct.unpack_from("<Q", image, 40)[0]
        dynamic = struct.unpack_from("<Q", image, sections + 192 + 24)[0]
        struct.pack_into("<qQ", image, dynamic, 0, 0)
        (work.modules / "module.prx").write_bytes(image)
        registry, result = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [])
        code, _, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (0, ""))
        self.assertEqual(json.loads(result.read_text())["missing_libraries"], {})
        struct.pack_into("<qQ", image, dynamic, 1, 1)
        struct.pack_into("<qQ", image, dynamic + 16, 0, 0)
        self.assertEqual(import_audit.elf_imports("module.prx", image)[1], {"libc.prx"})

    def test_read_modules_uses_pe_exports_and_no_host_imports(self):
        module = self.work.modules / "libc.prx.guest.prx"
        module.write_bytes(build_pe(["sceKernelGettimeofday#guest", "sceKernelSleep"]))

        imports, exports, windows, identities = import_audit.read_modules([self.work.modules])

        self.assertEqual(windows, {module.name: {"sceKernelGettimeofday#guest", "sceKernelSleep"}})
        self.assertEqual(identities, {module.name: (None, ())})
        self.assertEqual(imports, {module.name: ([], [])})
        self.assertEqual(exports, {
            "sceKernelGettimeofday": [module.name],
            "sceKernelSleep": [module.name],
        })

    def test_pe32_uses_its_own_directory_layout(self):
        image = bytearray(build_pe(["alpha"]))
        struct.pack_into("<H", image, 0x58, 0x10b)
        struct.pack_into("<I", image, 0x58 + 92, 16)
        struct.pack_into("<II", image, 0x58 + 96, 0x1000, 56)
        self.assertEqual(import_audit.pe_exports(Path("lib.prx"), image), {"alpha"})

    def test_pe_imports_reader(self):
        path = Path("lib.prx")
        self.assertEqual(import_audit.pe_imports(path, build_pe_with_imports(["KERNEL32.dll", "libSceIme.prx"], ["alpha"])),
                         {"KERNEL32.dll", "libSceIme.prx"})
        self.assertEqual(import_audit.pe_imports(path, build_pe_with_imports([], ["alpha"])), set())
        self.assertEqual(import_audit.pe_imports(path, build_pe(["alpha"])), set())
        image = build_pe_with_imports(["libSceIme.prx"], ["alpha"])
        for cut in (0x3c, 0x60, 0x210):
            with self.subTest(cut=cut):
                with self.assertRaisesRegex(import_audit.AuditError, "lib.prx"):
                    import_audit.pe_imports(path, image[:cut])

    def test_pe_imports_without_an_import_directory(self):
        image = bytearray(build_pe_with_imports(["libSceIme.prx"], ["alpha"]))
        struct.pack_into("<I", image, 0x58 + 108, 1)
        self.assertEqual(import_audit.pe_imports(Path("lib.prx"), image), set())
        struct.pack_into("<I", image, 0x58 + 108, 16)
        struct.pack_into("<II", image, 0x58 + 120, 0, 0)
        self.assertEqual(import_audit.pe_imports(Path("lib.prx"), image), set())

    def test_pe_import_table_must_terminate(self):
        image = bytearray(build_pe_with_imports(["libSceIme.prx"], ["alpha"]))
        struct.pack_into("<I", image, 0x58 + 124, 20)
        with self.assertRaisesRegex(import_audit.AuditError, "NUL-terminated"):
            import_audit.pe_imports(Path("lib.prx"), image)

    def test_pe_import_entry_must_name_a_library(self):
        image = bytearray(build_pe_with_imports(["libSceIme.prx"], ["alpha"]))
        struct.pack_into("<II", image, 0x200 + 12, 0, 1)
        with self.assertRaisesRegex(import_audit.AuditError, "names no library"):
            import_audit.pe_imports(Path("lib.prx"), image)

    def test_pe_import_name_must_be_inside_a_section(self):
        image = bytearray(build_pe_with_imports(["libSceIme.prx"], ["alpha"]))
        struct.pack_into("<I", image, 0x200 + 12, 0xffffff)
        with self.assertRaisesRegex(import_audit.AuditError, "not inside any section"):
            import_audit.pe_imports(Path("lib.prx"), image)

    def test_host_dependency_gap_fails(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(build_pe_with_imports([], ["AAAAAAAAAAA"]))
        (work.libs / "libSceVideoOut.prx").write_bytes(build_pe_with_imports(
            ["KERNEL32.dll", "libc.prx", "libSceIme.prx", "libSceKeyboard.prx"], ["BBBBBBBBBBB"]))
        registry = work.root / "game.json"
        write_registry(registry, [("AAAAAAAAAAA", "libc.prx")])
        result = work.root / "audit.json"
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["missing_host_dependencies"], [
            {"importer": "libSceVideoOut.prx", "chain": ["libSceVideoOut.prx", "libSceIme.prx"]},
            {"importer": "libSceVideoOut.prx", "chain": ["libSceVideoOut.prx", "libSceKeyboard.prx"]},
        ])
        self.assertIn("Importer: libSceVideoOut.prx Chain: libSceVideoOut.prx -> libSceIme.prx", out)
        self.assertIn("Importer: libSceVideoOut.prx Chain: libSceVideoOut.prx -> libSceKeyboard.prx", out)
        self.assertNotIn("KERNEL32", out)

    def test_transitive_host_dependency_reports_chain(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_pe_with_imports(["libSceB.prx"], ["AAAAAAAAAAA"]))
        (work.libs / "libSceB.prx").write_bytes(build_pe_with_imports(["libSceMissing.prx"], ["BBBBBBBBBBB"]))
        registry = work.root / "game.json"
        write_registry(registry, [])
        result = work.root / "audit.json"
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["missing_host_dependencies"], [
            {"importer": "libSceA.prx", "chain": ["libSceA.prx", "libSceB.prx", "libSceMissing.prx"]},
            {"importer": "libSceB.prx", "chain": ["libSceB.prx", "libSceMissing.prx"]},
        ])
        self.assertIn("Importer: libSceA.prx Chain: libSceA.prx -> libSceB.prx -> libSceMissing.prx", out)

    def test_host_dependency_satisfied_by_module(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_pe_with_imports(["libSceIme.prx"], ["AAAAAAAAAAA"]))
        (work.modules / "libSceIme.prx").write_bytes(exporting())
        registry = work.root / "game.json"
        write_registry(registry, [])
        code, out, err = work.run(registry)
        self.assertEqual((code, err), (0, ""))
        self.assertNotIn("Host dependencies", out)

    def test_complete_host_dependencies_pass(self):
        work = self.work
        (work.libs / "libc.prx").write_bytes(build_pe_with_imports([], ["AAAAAAAAAAA"]))
        (work.libs / "libSceVideoOut.prx").write_bytes(build_pe_with_imports(["libc.prx"], ["BBBBBBBBBBB"]))
        registry = work.root / "game.json"
        write_registry(registry, [])
        code, out, err = work.run(registry)
        self.assertEqual((code, err), (0, ""))
        self.assertNotIn("Host dependencies", out)

    def test_pe_host_dependencies_ignore_library_name_case(self):
        work = self.work
        (work.libs / "libSceB.prx").write_bytes(build_pe_with_imports([], ["BBBBBBBBBBB"]))
        registry, report = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [])
        for dependency in ("LIBSCEB.PRX", "libsceb.prx", "LiBsCeB.PrX"):
            with self.subTest(dependency=dependency):
                (work.libs / "libSceA.prx").write_bytes(build_pe_with_imports([dependency], ["AAAAAAAAAAA"]))
                code, out, err = work.run(registry, "--json", str(report))
                self.assertEqual((code, err), (0, ""), out)
                self.assertEqual(json.loads(report.read_text())["missing_host_dependencies"], [])

    def test_pe_host_dependency_case_does_not_hide_a_transitive_gap(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_pe_with_imports(["LIBSCEB.PRX"]))
        (work.libs / "libSceB.prx").write_bytes(build_pe_with_imports(["LIBSCEMISSING.PRX"]))
        registry, report = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [])
        code, _, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (1, ""))
        self.assertEqual(json.loads(report.read_text())["missing_host_dependencies"], [
            {"importer": "libSceA.prx", "chain": ["libSceA.prx", "libSceB.prx", "LIBSCEMISSING.PRX"]},
            {"importer": "libSceB.prx", "chain": ["libSceB.prx", "LIBSCEMISSING.PRX"]},
        ])

    def test_pe_origin_host_dependency_keeps_case_and_transitive_gaps(self):
        work = self.work
        (work.libs / "libSceB.prx").write_bytes(build_pe_with_imports(["LIBSCEMISSING.PRX"]))
        registry, report = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [])
        for prefix in ("$ORIGIN/", "${ORIGIN}/", "$ORIGIN/../Plugins/"):
            with self.subTest(prefix=prefix):
                (work.libs / "libSceA.prx").write_bytes(build_pe_with_imports([prefix + "LIBSCEB.PRX"]))
                code, _, err = work.run(registry, "--json", str(report))
                self.assertEqual((code, err), (1, ""))
                self.assertEqual(json.loads(report.read_text())["missing_host_dependencies"], [
                    {"importer": "libSceA.prx", "chain": ["libSceA.prx", "libSceB.prx", "LIBSCEMISSING.PRX"]},
                    {"importer": "libSceB.prx", "chain": ["libSceB.prx", "LIBSCEMISSING.PRX"]},
                ])

    def test_elf_origin_host_dependency_keeps_pe_child_case(self):
        work = self.work
        (work.libs / "libSceB.prx").write_bytes(build_pe_with_imports(["LIBSCEC.PRX"]))
        (work.libs / "libSceC.prx").write_bytes(exporting())
        registry, report = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [])
        for prefix in ("$ORIGIN/", "${ORIGIN}/", "$ORIGIN/../Plugins/"):
            with self.subTest(prefix=prefix):
                (work.libs / "libSceA.prx").write_bytes(build_elf([], [prefix + "libSceB.prx"]))
                code, out, err = work.run(registry, "--json", str(report))
                self.assertEqual((code, err), (0, ""), out)
                self.assertEqual(json.loads(report.read_text())["missing_host_dependencies"], [])

    def test_pe_host_dependency_can_find_a_module_with_different_case(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_pe_with_imports(["LIBSCEIME.PRX"]))
        (work.modules / "libSceIme.prx").write_bytes(exporting())
        registry = work.root / "game.json"
        write_registry(registry, [])
        code, out, err = work.run(registry)
        self.assertEqual((code, err), (0, ""), out)

    def test_macho_absent_weak_library_is_optional_but_present_library_is_traversed(self):
        work = self.work
        root = work.libs / "root.prx"
        image = bytearray(build_macho([], ["@rpath/optional.prx"]))
        struct.pack_into("<I", image, 32, 0x80000018)
        root.write_bytes(image)
        self.assertEqual(import_audit.read_host_imports(root), {"optional.prx"})
        registry, report = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [])
        code, out, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (0, ""), out)
        self.assertEqual(json.loads(report.read_text())["missing_host_dependencies"], [])

        (work.libs / "optional.prx").write_bytes(build_macho([], ["@rpath/required.prx"]))
        code, out, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (1, ""), out)
        self.assertEqual(json.loads(report.read_text())["missing_host_dependencies"], [
            {"importer": "optional.prx", "chain": ["optional.prx", "required.prx"]},
            {"importer": "root.prx", "chain": ["root.prx", "optional.prx", "required.prx"]},
        ])

    def test_pe_host_dependency_can_find_a_converted_pe_module_with_different_case(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_pe_with_imports(["LIBSCEIME.PRX"]))
        (work.modules / "libSceIme.prx.guest.prx").write_bytes(build_pe_with_imports([]))
        registry, report = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [])
        code, out, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (0, ""), out)
        self.assertEqual(json.loads(report.read_text())["missing_host_dependencies"], [])

    def test_elf_host_dependency_case_stays_significant_in_a_mixed_graph(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_pe_with_imports(["LIBSCEB.PRX"]))
        (work.libs / "libSceB.prx").write_bytes(build_elf([], ["LIBSCEC.PRX"]))
        (work.libs / "libSceC.prx").write_bytes(exporting())
        registry, report = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [])
        code, _, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (1, ""))
        self.assertEqual(json.loads(report.read_text())["missing_host_dependencies"], [
            {"importer": "libSceA.prx", "chain": ["libSceA.prx", "libSceB.prx", "LIBSCEC.PRX"]},
            {"importer": "libSceB.prx", "chain": ["libSceB.prx", "LIBSCEC.PRX"]},
        ])

    def test_pe_host_dependency_rejects_ambiguous_case_variants(self):
        work = self.work
        other = work.root / "other-libs"
        other.mkdir()
        (work.libs / "libSceA.prx").write_bytes(build_pe_with_imports(["LIBSCEB.PRX"]))
        (work.libs / "libSceB.prx").write_bytes(build_pe_with_imports([], ["AAAAAAAAAAA"]))
        (other / "LIBSCEB.prx").write_bytes(build_pe_with_imports([], ["BBBBBBBBBBB"]))
        registry, report = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [])
        report.write_bytes(b"previous complete report")
        code, out, err = work.run(registry, "--libs", str(other), "--json", str(report))
        self.assertEqual((code, out), (2, ""))
        self.assertIn("ambiguous Windows host library", err)
        self.assertEqual(report.read_bytes(), b"previous complete report")

    def test_pe_host_dependency_cycle_with_different_case_terminates(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_pe_with_imports(["LIBSCEB.PRX"]))
        (work.libs / "libSceB.prx").write_bytes(build_pe_with_imports(["LIBSCEA.PRX"]))
        registry = work.root / "game.json"
        write_registry(registry, [])
        code, out, err = work.run(registry)
        self.assertEqual((code, err), (0, ""), out)

    def test_elf_host_dependencies_are_walked(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_elf(
            [("AAAAAAAAAAA", 1, GLOBAL_FUNCTION)], ["libSceGhost.prx", "KERNEL32.dll"]))
        registry = work.root / "game.json"
        write_registry(registry, [])
        result = work.root / "audit.json"
        code, out, err = work.run(registry, "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        data = json.loads(result.read_text())
        self.assertEqual(data["missing_host_dependencies"], [
            {"importer": "libSceA.prx", "chain": ["libSceA.prx", "libSceGhost.prx"]},
        ])
        self.assertNotIn("KERNEL32", out)

    def test_conflicting_host_libraries_are_ambiguous(self):
        first, second = self.work.libs, self.work.root / "other-libs"
        second.mkdir()
        (first / "libSceA.prx").write_bytes(build_pe_with_imports(["libSceB.prx"], ["AAAAAAAAAAA"]))
        (second / "libSceA.prx").write_bytes(build_pe_with_imports([], ["AAAAAAAAAAA"]))
        with self.assertRaisesRegex(import_audit.AuditError, "ambiguous"):
            import_audit.built_host_dependencies([first, second])


    def test_elf_unnamed_defined_symbol_is_not_an_export(self):
        image = bytearray(exporting("alpha"))
        section_offset = struct.unpack_from("<Q", image, 40)[0]
        symbol_offset = struct.unpack_from("<Q", image, section_offset + 64 + 24)[0]
        struct.pack_into("<I", image, symbol_offset + 24, 0)
        self.assertEqual(import_audit.elf_exports(Path("lib.prx"), image), set())

    def test_elf_preserves_non_utf8_symbol_bytes(self):
        image = bytearray(exporting("alpha"))
        image[65] = 0xff
        self.assertEqual(import_audit.elf_exports(Path("lib.prx"), image), {"\udcfflpha"})

    def test_elf_rejects_missing_regular_symbol_section(self):
        image = build_elf([("alpha", 3, GLOBAL_FUNCTION)])
        with self.assertRaisesRegex(import_audit.AuditError, "section index"):
            import_audit.elf_exports(Path("lib.prx"), image)
        self.assertEqual(import_audit.elf_exports(Path("lib.prx"), build_elf([("absolute", 0xfff1, GLOBAL_FUNCTION)])), {"absolute"})

    def test_pe_forwarder_cannot_end_outside_export_directory(self):
        image = bytearray(build_pe(["alpha"]))
        struct.pack_into("<I", image, 0x200 + 40, 0x1032)
        struct.pack_into("<II", image, 0x58 + 112, 0x1000, 55)
        with self.assertRaisesRegex(import_audit.AuditError, "forwarder"):
            import_audit.pe_exports(Path("lib.prx"), image)

    def test_pe_forwarder_inside_export_directory_keeps_public_name(self):
        image = bytearray(build_pe(["alpha"]))
        target = b"NTDLL.#27\0"
        image[0x238:0x238] = target
        struct.pack_into("<I", image, 0x200 + 40, 0x1038)
        struct.pack_into("<II", image, 0x58 + 112, 0x1000, 56 + len(target))
        struct.pack_into("<I", image, 0x58 + 240 + 8, 56 + len(target))
        struct.pack_into("<I", image, 0x58 + 240 + 16, 56 + len(target))
        struct.pack_into("<I", image, 0x58 + 280 + 20, 0x238 + len(target))
        self.assertEqual(import_audit.pe_exports(Path("lib.prx"), image), {"alpha"})

    def pe_forwarded_export(self, name, target):
        image = bytearray(build_pe([name]))
        size = struct.unpack_from("<I", image, 0x58 + 116)[0]
        pointer = 0x200 + size
        target = target.encode("ascii") + b"\0"
        image[pointer:pointer] = target
        struct.pack_into("<I", image, 0x200 + 40, 0x1000 + size)
        for field in (8, 16):
            struct.pack_into("<I", image, 0x58 + 240 + field, size + len(target))
        struct.pack_into("<II", image, 0x58 + 112, 0x1000, size + len(target))
        struct.pack_into("<I", image, 0x58 + 280 + 20, pointer + len(target))
        return image

    def test_pe_forwarders_require_a_module_and_named_or_ordinal_target(self):
        for target in ("", "NoDot", ".Target", "KERNEL32.", "KERNEL32.#", "KERNEL32.#x", "KERNEL32.#1x", "KERNEL32.#-1", "KERNEL32.#+1"):
            with self.subTest(target=target), self.assertRaisesRegex(import_audit.AuditError, "invalid export forwarder"):
                import_audit.pe_exports(Path("lib.prx"), self.pe_forwarded_export("alpha", target))
        for target in ("NTDLL.#27", "KERNEL32.Sleep", "module.name.with.dots", "Module.?Func@@YAHXZ", "api-ms-win-core-file-l1-1-0.CreateFileW"):
            with self.subTest(target=target):
                self.assertEqual(import_audit.pe_exports(Path("lib.prx"), self.pe_forwarded_export("alpha", target)), {"alpha"})

    def test_malformed_forwarder_preserves_previous_audit_report(self):
        work = self.work
        registry, report = work.root / "game.registry.json", work.root / "audit.json"
        library = work.libs / "libExample.prx"
        write_registry(registry, [("AAAAAAAAAAA", "libExample.prx")])
        library.write_bytes(self.pe_forwarded_export("AAAAAAAAAAA", "NoDot"))
        report.write_bytes(b"previous audit")
        code, output, errors = work.run(registry, "--json", str(report))
        self.assertEqual((code, output), (2, ""))
        self.assertIn("invalid export forwarder", errors)
        self.assertIn(str(library), errors)
        self.assertNotIn("Traceback", errors)
        self.assertEqual(report.read_bytes(), b"previous audit")

    def test_pe_export_name_pointer_table_must_be_sorted(self):
        image = build_pe(["beta", "alpha"])
        with self.assertRaisesRegex(import_audit.AuditError, "sorted"):
            import_audit.pe_exports(Path("lib.prx"), image)

    def test_pe_export_name_must_be_ascii(self):
        image = bytearray(build_pe(["alpha"]))
        image[0x200 + 50:0x200 + 52] = b"\xc3\xa9"
        with self.assertRaisesRegex(import_audit.AuditError, "ASCII"):
            import_audit.pe_exports(Path("lib.prx"), image)

    def test_libraries_with_conflicting_basenames_are_not_merged(self):
        first, second = self.work.libs, self.work.root / "other-libs"
        second.mkdir()
        (first / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        (second / "libSceA.prx").write_bytes(exporting("BBBBBBBBBBB"))
        with self.assertRaisesRegex(import_audit.AuditError, "ambiguous"):
            import_audit.built_libraries([first, second])
        (second / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        self.assertEqual(import_audit.built_libraries([first, second, first]), ({"AAAAAAAAAAA": ["libSceA.prx"]}, {"libSceA.prx"}))

    def test_json_output_cannot_overwrite_registry_or_names(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "game.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        before = registry.read_bytes()
        code, out, err = work.run(registry, "--json", str(registry))
        self.assertEqual((code, out), (2, ""))
        self.assertIn("input", err)
        self.assertEqual(registry.read_bytes(), before)
        names = work.root / "names.csv"
        names.write_text("AAAAAAAAAAA name\n")
        code, out, err = work.run(registry, "--json", str(names), "--names", str(names))
        self.assertEqual((code, out), (2, ""))
        self.assertEqual(names.read_text(), "AAAAAAAAAAA name\n")

    def test_json_output_cannot_overwrite_hard_linked_input(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "game.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        output = work.root / "hard-link.json"
        os.link(registry, output)
        before = registry.read_bytes()
        code, out, err = work.run(registry, "--json", str(output))
        self.assertEqual((code, out), (2, ""))
        self.assertIn("input", err)
        self.assertEqual(registry.read_bytes(), before)

    def test_symbolic_link_loops_are_reported_as_failures(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "game.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        loop = work.root / "loop.json"
        try:
            loop.symlink_to(loop.name)
        except (OSError, NotImplementedError):
            self.skipTest("symbolic links are unavailable")
        for arguments in ((registry, "--json", str(loop)), (loop, "--json", str(work.root / "audit.json"))):
            with self.subTest(arguments=arguments):
                code, out, err = work.run(*arguments)
                self.assertEqual((code, out), (2, ""))
                self.assertTrue(err.startswith("FAIL: "), err)
                self.assertFalse((work.root / "audit.json").exists())

    def test_json_output_preserves_shared_source_cmake_inputs(self):
        work = self.work
        name = "scePending"
        nid = nid_names.compute_nid(name)
        write_source(work.source, "libOwner", STUB_SOURCE.format(name=name))
        shared = work.source / "libShared"
        shared.mkdir()
        cmake = shared / "CMakeLists.txt"
        cmake.write_text('include(${CMAKE_CURRENT_SOURCE_DIR}/../libOwner/OwnerLibrary.cmake)\n', encoding="utf-8")
        before = cmake.read_bytes()
        (work.libs / "libShared.prx").write_bytes(exporting(nid))
        registry = work.root / "game.json"
        write_registry(registry, [(nid, "libShared.prx")])
        outputs = [cmake]
        for kind in ("symlink", "hardlink"):
            alias = work.root / (kind + ".json")
            try:
                if kind == "symlink":
                    alias.symlink_to(cmake)
                else:
                    os.link(cmake, alias)
            except (OSError, NotImplementedError):
                continue
            outputs.append(alias)
        for output in outputs:
            with self.subTest(output=output):
                code, out, err = work.run(registry, "--json", str(output))
                self.assertEqual((code, out), (2, ""))
                self.assertIn("JSON output would overwrite an input file", err)
                self.assertEqual(cmake.read_bytes(), before)
                self.assertEqual(output.read_bytes(), before)
        report = work.root / "audit.json"
        code, _, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (0, ""))
        record, = json.loads(report.read_text(encoding="utf-8"))["imports"]
        self.assertEqual((record["class"], record["name"]), ("stub", name))
        self.assertEqual(cmake.read_bytes(), before)

    def test_git_stamp_uses_selected_source_tree(self):
        completed = type("Completed", (), {"stdout": "abcdef\n"})()
        with patch.object(import_audit.subprocess, "run", return_value=completed) as run:
            self.assertEqual(import_audit.git_stamp(self.work.source), ("abcdef", True))
        self.assertEqual([call.args[0][2] for call in run.call_args_list], [str(self.work.source), str(self.work.source)])

    def test_json_keeps_source_commit_when_a_broken_submodule_prevents_status(self):
        work = self.work
        command = ["git", "-C", str(work.source)]
        identity = ["-c", "user.name=Audit test", "-c", "user.email=audit@example.invalid"]
        subprocess.run(command + ["init", "-q"], check=True, capture_output=True)
        subprocess.run(command + identity + ["commit", "--allow-empty", "-qm", "Source fixture"], check=True, capture_output=True)
        commit = subprocess.check_output(command + ["rev-parse", "HEAD"], text=True).strip()
        (work.source / ".gitmodules").write_text(
            '[submodule "damaged"]\n\tpath = damaged\n\turl = https://example.invalid/damaged.git\n', encoding="utf-8")
        subprocess.run(command + ["add", ".gitmodules"], check=True, capture_output=True)
        subprocess.run(command + ["update-index", "--add", "--cacheinfo", "160000", commit, "damaged"], check=True, capture_output=True)
        subprocess.run(command + identity + ["commit", "-qm", "Submodule fixture"], check=True, capture_output=True)
        damaged = work.source / "damaged"
        damaged.mkdir()
        (damaged / ".git").write_text("gitdir: ../missing-submodule-git\n", encoding="utf-8")
        commit = subprocess.check_output(command + ["rev-parse", "HEAD"], text=True).strip()
        status = subprocess.run(command + ["status", "--porcelain"], capture_output=True)
        self.assertNotEqual(status.returncode, 0)
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry, report = work.root / "game.json", work.root / "audit.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        code, _, err = work.run(registry, "--json", str(report))
        self.assertEqual((code, err), (0, ""))
        data = json.loads(report.read_text(encoding="utf-8"))
        self.assertEqual(data["source_commit"], commit)
        self.assertIsNone(data["source_dirty"])
        self.assertEqual(data["unique_by_class"], {"implemented": 1, "partial": 0, "stub": 0, "absent": 0, "module": 0})

    def test_git_stamp_keeps_commit_when_status_cannot_start(self):
        completed = subprocess.CompletedProcess([], 0, stdout="abcdef\n")
        with patch.object(import_audit.subprocess, "run", side_effect=[completed, OSError("status unavailable")]):
            self.assertEqual(import_audit.git_stamp(self.work.source), ("abcdef", None))

    def test_macho_libraries_export_their_trie_names_and_dylib_dependencies(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_macho(["AAAAAAAAAAA", "BBBBBBBBBBB#A#A"], ["@rpath/libkernel.prx", "/usr/lib/libSystem.B.dylib"]))
        (work.libs / "libSceB.prx").write_bytes(build_macho(["AAAAAAAAAAA"], trie_command=0x80000022))
        (work.libs / "libSceC.prx").write_bytes(build_macho(["CCCCCCCCCCC#A#A"], trie_command=0x22))
        exports, libraries = import_audit.built_libraries([work.libs])
        self.assertEqual(exports, {"AAAAAAAAAAA": ["libSceA.prx", "libSceB.prx"], "BBBBBBBBBBB": ["libSceA.prx"],
                                   "CCCCCCCCCCC": ["libSceC.prx"]})
        self.assertEqual(libraries, {"libSceA.prx", "libSceB.prx", "libSceC.prx"})
        direct, windows, elf = import_audit.built_host_dependencies([work.libs])
        self.assertEqual(direct, {"libSceA.prx": ["libkernel.prx"], "libSceB.prx": [], "libSceC.prx": []})
        self.assertEqual((windows, elf), (set(), {}))

    def test_macho_export_range_must_be_in_its_load_command(self):
        for command, length in ((0x22, 40), (0x80000022, 40), (0x80000033, 8)):
            with self.subTest(command=command):
                image = bytearray(build_macho(["AAAAAAAAAAA"], trie_command=command))
                struct.pack_into("<I", image, 36, length)
                with self.assertRaisesRegex(import_audit.AuditError, "Mach-O.*command"):
                    import_audit.read_exports(self.work.libs / "short.prx", bytes(image))

    def test_malformed_macho_export_tries_are_audit_errors(self):
        path = self.work.libs / "libSceA.prx"
        image = bytearray(build_macho(["AAAAAAAAAAA"]))
        image[image.index(b"\0\x01_AAAAAAAAAAA") + 1] = 0x7f
        with self.assertRaisesRegex(import_audit.AuditError, "export trie"):
            import_audit.read_exports(path, bytes(image))
        image = bytearray(build_macho(["AAAAAAAAAAA"]))
        image[20:24] = struct.pack("<I", 0x1000)
        with self.assertRaisesRegex(import_audit.AuditError, "Mach-O load commands"):
            import_audit.read_exports(path, bytes(image))

    def test_library_directories(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(build_pe(["AAAAAAAAAAA"]))
        (work.libs / "libSceB.prx").write_bytes(exporting("AAAAAAAAAAA", "BBBBBBBBBBB"))
        exports, libraries = import_audit.built_libraries([work.libs])
        self.assertEqual(exports, {"AAAAAAAAAAA": ["libSceA.prx", "libSceB.prx"], "BBBBBBBBBBB": ["libSceB.prx"]})
        self.assertEqual(libraries, {"libSceA.prx", "libSceB.prx"})
        (work.libs / "libSceC.prx").write_bytes(b"text")
        with self.assertRaisesRegex(import_audit.AuditError, r"libSceC.prx: neither ELF, PE nor Mach-O"):
            import_audit.built_libraries([work.libs])
        with self.assertRaisesRegex(import_audit.AuditError, "no .prx files"):
            import_audit.built_libraries([work.modules])
        with self.assertRaisesRegex(import_audit.AuditError, "not a directory"):
            import_audit.built_libraries([work.root / "absent"])

    def test_registry_errors(self):
        path = self.work.root / "registry.json"
        path.write_text("{}")
        with self.assertRaisesRegex(import_audit.AuditError, "JSON list"):
            import_audit.read_registry(path)
        path.write_text("[1")
        with self.assertRaisesRegex(import_audit.AuditError, "cannot read registry"):
            import_audit.read_registry(path)
        path.write_bytes(b"\xff\xfe\x00")
        with self.assertRaisesRegex(import_audit.AuditError, "cannot read registry"):
            import_audit.read_registry(path)
        path.write_text('[{"nid": "AAAAAAAAAAA"}]')
        with self.assertRaisesRegex(import_audit.AuditError, r"entry 0 needs string fields"):
            import_audit.read_registry(path)
        write_registry(path, [("AAAAAAAAAAA", ""), ("bad\x01nid", "")])
        with self.assertRaisesRegex(import_audit.AuditError, r"entry 1 has an invalid import symbol 'bad\\x01nid'"):
            import_audit.read_registry(path)
        write_registry(path, [("AAAAAAAAAAA#A#B", "libSceA.prx")], encoding="utf-8-sig")
        self.assertEqual(import_audit.read_registry(path), [("AAAAAAAAAAA", "libSceA.prx", False)])

    def test_duplicate_registry_keys_cannot_hide_an_absent_import(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "game.registry.json"
        report = work.root / "audit.json"
        registry.write_text('[{"nid":"BBBBBBBBBBB","nid":"AAAAAAAAAAA","library":"libSceA.prx"}]', encoding="utf-8")
        code, out, err = work.run(registry, "--json", str(report))
        self.assertEqual(code, 2, (out, err))
        self.assertIn("duplicate JSON key 'nid'", err)
        self.assertFalse(report.exists())

    def test_duplicate_registry_library_and_weak_fields_are_rejected(self):
        registry = self.work.root / "game.registry.json"
        for fields, repeated in ((('"library":"first.prx"', '"library":"second.prx"'), "library"),
                                 (('"weak":true', '"weak":false'), "weak")):
            with self.subTest(repeated=repeated):
                registry.write_text('[{"nid":"AAAAAAAAAAA","library":"libSceA.prx",' + ','.join(fields) + '}]', encoding="utf-8")
                with self.assertRaisesRegex(import_audit.AuditError, f"duplicate JSON key '{repeated}'"):
                    import_audit.read_registry(registry)

    def test_names_never_download(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "game.json"
        write_registry(registry, [(MESSAGE_NID, "libSceA.prx"), ("DDDDDDDDDDD", "libSceA.prx")])
        with patch.object(nid_names.urllib.request, "urlretrieve", side_effect=AssertionError("download attempted")):
            code, _, err = work.run(registry, "--names", str(work.root / "missing.csv"))
        self.assertEqual(code, 2)
        self.assertIn("never downloads", err)
        names = work.root / "aerolib.csv"
        names.write_text(f"{MESSAGE_NID} {MESSAGE_NAME}\nDDDDDDDDDDD wrongname\n")
        result = work.root / "named.json"
        work.run(registry, "--names", str(names), "--json", str(result))
        named = {record["nid"]: record for record in json.loads(result.read_text())["imports"]}
        self.assertEqual((named[MESSAGE_NID]["name"], named[MESSAGE_NID]["name_verified"]), (MESSAGE_NAME, True))
        self.assertEqual((named["DDDDDDDDDDD"]["name"], named["DDDDDDDDDDD"]["name_verified"]), ("wrongname", False))

    def test_names_file_without_nid_records_is_an_audit_error(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "game.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        names = work.root / "empty.csv"
        for content in ("", "# no records\n"):
            with self.subTest(content=content):
                names.write_text(content)
                code, out, err = work.run(registry, "--names", str(names))
                self.assertEqual((code, out), (2, ""))
                self.assertIn("FAIL: ", err)
                self.assertIn("database contains no valid NID records", err)

    def test_conservation_check_fires(self):
        records = [{"references": 2, "class": "absent"}, {"references": 1, "class": "stub"}]
        import_audit.check_conservation(3, records)
        with self.assertRaisesRegex(import_audit.AuditError, "3 classified"):
            import_audit.check_conservation(4, records)
        with self.assertRaisesRegex(import_audit.AuditError, "unknown classes"):
            import_audit.check_conservation(1, [{"references": 1, "class": "lost"}])

    def test_errors_exit_two_with_the_failing_value(self):
        work = self.work
        (work.libs / "libSceA.prx").write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "game.json"
        write_registry(registry, [("bad name", "libSceA.prx")])
        code, out, err = work.run(registry)
        self.assertEqual((code, out), (2, ""))
        self.assertIn("game.json: entry 0 has an invalid import symbol 'bad name'", err)

    def test_unreadable_library_and_unwritable_json_exit_two(self):
        work = self.work
        library = work.libs / "libSceA.prx"
        library.write_bytes(exporting("AAAAAAAAAAA"))
        registry = work.root / "game.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceA.prx")])
        code, out, err = work.run(registry, "--json", str(work.modules))
        self.assertEqual((code, out), (2, ""))
        self.assertIn("FAIL: ", err)
        self.assertIn(str(work.modules), err)
        denied = PermissionError(13, "Permission denied", str(library))
        with patch.object(Path, "read_bytes", side_effect=denied):
            code, out, err = work.run(registry)
        self.assertEqual((code, out), (2, ""))
        self.assertIn(f"FAIL: Permission denied: {library}", err)

    def test_strict_stubs_fails_only_for_referenced_throwing_providers(self):
        name = "sceExamplePending"
        nid = nid_names.compute_nid(name)
        registry = self.work.root / "game.json"
        output = self.work.root / "audit.json"
        (self.work.libs / "libSceExample.prx").write_bytes(exporting(nid))
        block = "int APS5_VABI {name}(int value) {{ {{ NotImplemented_nid_no_patch(__func__); }} return 0; }}\n"
        for form in (STUB_SOURCE, block):
            write_source(self.work.source, "libSceExample", form.format(name=name))
            for weak in (False, True):
                with self.subTest(form=form, weak=weak):
                    write_registry(registry, [(nid, "libSceExample.prx", weak)])
                    self.assertEqual(self.work.run(registry)[0], 0)
                    code, out, err = self.work.run(registry, "--strict-stubs", "--json", str(output))
                    self.assertEqual((code, err), (1, ""))
                    self.assertIn("stub", out)
                    self.assertEqual(json.loads(output.read_text(encoding="utf-8"))["unique_by_class"]["stub"], 1)
        write_source(self.work.source, "libSceExample", DONE_SOURCE.format(name=name)
                     + STUB_SOURCE.format(name="sceUnreferencedPending"))
        self.assertEqual(self.work.run(registry, "--strict-stubs")[0], 0)

    def test_conditional_stubs_reads_utf8_source_with_explicit_encoding(self):
        original_read_text = Path.read_text
        recorded_calls = []

        def recording_read_text(path_self, *args, **kwargs):
            recorded_calls.append((path_self, kwargs))
            return original_read_text(path_self, *args, **kwargs)

        with tempfile.TemporaryDirectory() as directory:
            lib_dir = Path(directory)
            cpp_file = lib_dir / "Export.cpp"
            cpp_file.write_bytes(f"// Non-ASCII \u2014 em-dash\n{DONE_SOURCE.format(name='sceCustomStub')}".encode("utf-8"))
            with patch.object(Path, "read_text", side_effect=recording_read_text, autospec=True):
                stubs = import_audit.conditional_stubs(lib_dir)
            self.assertEqual(stubs, {"sceCustomStub"})
            self.assertTrue(recorded_calls)
            self.assertEqual(recorded_calls[0][1].get("encoding"), "utf-8")


class StrictProviderTests(unittest.TestCase):
    def test_named_provider_mismatch_is_optional_failure(self):
        work = Workspace()
        self.addCleanup(work.close)
        (work.libs / "libSceExpected.prx").write_bytes(build_pe(["BBBBBBBBBBB"]))
        (work.libs / "libSceOther.prx").write_bytes(build_pe(["AAAAAAAAAAA"]))
        registry = work.root / "registry.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceExpected.prx"), ("BBBBBBBBBBB", "libSceExpected.prx")])
        result = work.root / "audit.json"
        self.assertEqual(work.run(registry)[0], 0)
        code, out, err = work.run(registry, "--strict-providers", "--json", str(result))
        self.assertEqual((code, err), (1, ""))
        report = json.loads(result.read_text())
        self.assertEqual(report["library_mismatch"], 1)
        mismatched = next(record for record in report["imports"] if record["nid"] == "AAAAAAAAAAA")
        matching = next(record for record in report["imports"] if record["nid"] == "BBBBBBBBBBB")
        self.assertEqual(mismatched["providers"], ["libSceOther.prx"])
        self.assertFalse(matching["library_mismatch"])
        self.assertIn("only by a library other than", out)
        mismatch_lines = [line for line in out.splitlines() if "AAAAAAAAAAA" in line]
        self.assertEqual(len(mismatch_lines), 1)
        self.assertIn("libSceExpected.prx", mismatch_lines[0])
        self.assertIn("libSceOther.prx", mismatch_lines[0])
        self.assertNotIn("BBBBBBBBBBB", out)

    def test_matching_provider_passes(self):
        work = Workspace()
        self.addCleanup(work.close)
        (work.libs / "libSceExpected.prx").write_bytes(build_pe(["AAAAAAAAAAA"]))
        registry = work.root / "registry.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceExpected.prx")])
        self.assertEqual(work.run(registry, "--strict-providers")[0], 0)

    def test_shared_libc_provider_remains_valid(self):
        work = Workspace()
        self.addCleanup(work.close)
        (work.libs / "libSceExpected.prx").write_bytes(build_pe([]))
        (work.libs / "libc.prx").write_bytes(build_pe(["AAAAAAAAAAA"]))
        registry = work.root / "registry.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceExpected.prx")])
        self.assertEqual(work.run(registry, "--strict-providers")[0], 0)

    def test_missing_provider_file_still_fails(self):
        work = Workspace()
        self.addCleanup(work.close)
        (work.libs / "libc.prx").write_bytes(build_pe(["AAAAAAAAAAA"]))
        registry = work.root / "registry.json"
        write_registry(registry, [("AAAAAAAAAAA", "libSceMissing.prx")])
        self.assertEqual(work.run(registry, "--strict-providers")[0], 1)

    def test_main_reconfigures_streams(self):
        class Stream:
            def __init__(self):
                self.encoding = None
                self.errors = None

            def reconfigure(self, encoding=None, errors=None):
                self.encoding = encoding
                self.errors = errors

            def write(self, text):
                pass

            def flush(self):
                pass

        out, err = Stream(), Stream()
        with patch.object(import_audit.sys, "stdout", out), patch.object(import_audit.sys, "stderr", err):
            try:
                import_audit.main([])
            except SystemExit:
                pass
        self.assertEqual(out.encoding, "utf-8")
        self.assertEqual(out.errors, "backslashreplace")
        self.assertEqual(err.encoding, "utf-8")
        self.assertEqual(err.errors, "backslashreplace")


class TakeTests(unittest.TestCase):
    def test_take_returns_slice_or_raises_outside_file(self):
        data = b"abcdef"
        self.assertEqual(import_audit.take(data, 1, 3, "f", "what"), b"bcd")
        for offset, size in ((-1, 2), (4, 3), (0, -1)):
            with self.assertRaisesRegex(import_audit.AuditError, "lies outside the file"):
                import_audit.take(data, offset, size, "f", "what")


class CStringTests(unittest.TestCase):
    def test_cstring_reads_terminated_text_inside_limit(self):
        data = b"xx" + b"name\0" + b"tail"
        self.assertEqual(import_audit.cstring(data, 2, len(data), "f", "what"), "name")
        with self.assertRaisesRegex(import_audit.AuditError, "NUL-terminated"):
            import_audit.cstring(b"no-terminator", 0, 13, "f", "what")

class PureHelperTests(unittest.TestCase):
    def test_origin_name_keeps_only_the_basename_after_origin(self):
        self.assertEqual(import_audit.origin_name("$ORIGIN/lib/libfoo.prx"), "libfoo.prx")
        self.assertEqual(import_audit.origin_name("${ORIGIN}/a/../libbar.sprx"), "libbar.sprx")

    def test_hashed_nid_hashes_symbols_and_passes_unencodable_ones_through(self):
        self.assertEqual(import_audit.hashed_nid("sceKernelUsleep"), "1jfXLRVzisc")
        self.assertEqual(import_audit.hashed_nid("sceKernelUsleep"), nid_names.compute_nid("sceKernelUsleep"))
        self.assertEqual(import_audit.hashed_nid("\udcff"), "\udcff")

    def test_origin_name_leaves_other_names_unchanged(self):
        self.assertEqual(import_audit.origin_name("libplain.prx"), "libplain.prx")
        self.assertIsNone(import_audit.origin_name(None))

    def test_module_stem_strips_the_known_suffix(self):
        self.assertEqual(import_audit.module_stem("Foo.sprx", fold=False), "Foo")
        self.assertEqual(import_audit.module_stem("Foo.debug_prx", fold=False), "Foo")

    def test_module_stem_folds_case_only_when_asked(self):
        self.assertEqual(import_audit.module_stem("Foo.PRX", fold=True), "foo")
        self.assertIsNone(import_audit.module_stem("Foo.PRX", fold=False))

    def test_module_stem_refuses_a_bare_suffix(self):
        self.assertIsNone(import_audit.module_stem(".prx", fold=False))
        self.assertIsNone(import_audit.module_stem("plain.txt", fold=False))

    def test_windows_extended_path_keeps_an_already_extended_path(self):
        path = "\\\\?\\C:\\x\\out.json"
        self.assertEqual(import_audit.windows_extended_path(path), path)

    @unittest.skipUnless(os.name == "nt", "Windows extended-length paths")
    def test_write_json_accepts_an_already_extended_path(self):
        with tempfile.TemporaryDirectory() as directory:
            local = Path(directory).resolve()
            share = Path("\\\\localhost\\" + local.drive[0] + "$" + str(local)[2:])
            for base in (local, share):
                with self.subTest(base=str(base)):
                    if not base.is_dir():
                        self.skipTest("administrative share unavailable")
                    output = import_audit.windows_extended_path(base / "out.json")
                    import_audit.write_json(Path(output), {"complete": True})
                    with open(output, encoding="utf-8") as report:
                        self.assertEqual(json.load(report), {"complete": True})

    def test_macho_uleb_decodes_a_multi_byte_value(self):
        data = bytes([0xe5, 0x8e, 0x26, 0x99])
        self.assertEqual(import_audit.macho_uleb(data, 0, len(data), "x"), (624485, 3))

    def test_macho_uleb_refuses_a_truncated_value(self):
        with self.assertRaisesRegex(import_audit.AuditError, "truncated uleb128"):
            import_audit.macho_uleb(bytes([0x80]), 0, 1, "x")

    def test_macho_uleb_refuses_an_overflowing_value(self):
        with self.assertRaisesRegex(import_audit.AuditError, "overflow"):
            import_audit.macho_uleb(bytes([0x80] * 11 + [0x01]), 0, 12, "x")

    def test_nids_of_prefers_an_explicit_alias(self):
        self.assertEqual(import_audit.nids_of("sceFoo", {"sceFoo": {"ABC"}}), {"ABC"})

    def test_nids_of_computes_the_nid_without_an_alias(self):
        name = "sceMsgDialogProgressBarSetValue"
        self.assertEqual(import_audit.nids_of(name, {}), {nid_names.compute_nid(name)})

    def test_top_level_statements_splits_on_semicolons_at_top_level(self):
        statements = [text for _, text in import_audit.top_level_statements("{a; b(1; 2);}")]
        self.assertEqual(statements[:2], ["a;", " b(1; 2);"])
class RegistryAndLabelTests(unittest.TestCase):
    def test_read_needed_registry_accepts_a_list_of_names(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "needed.json"
            path.write_text('["libA.prx", "libB.prx"]', encoding="utf-8")
            self.assertEqual(import_audit.read_needed_registry(path), ["libA.prx", "libB.prx"])

    def test_read_needed_registry_refuses_a_non_list_or_empty_names(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "needed.json"
            for text in ('{"a": 1}', '["", "x"]', '[1]'):
                with self.subTest(text=text):
                    path.write_text(text, encoding="utf-8")
                    with self.assertRaisesRegex(import_audit.AuditError, "JSON list of nonempty strings"):
                        import_audit.read_needed_registry(path)

    def test_read_needed_registry_refuses_unreadable_json(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "needed.json"
            path.write_text("[not json", encoding="utf-8")
            with self.assertRaisesRegex(import_audit.AuditError, "cannot read needed libraries"):
                import_audit.read_needed_registry(path)

    def test_label_names_the_import_and_its_module(self):
        record = {"nid": "abc", "name": "sceFoo", "weak": False, "module": "libA"}
        self.assertEqual(import_audit.label(record), "abc  sceFoo  (imported by libA)")
        self.assertEqual(import_audit.label({"nid": "abc", "name": None, "weak": True}), "abc  (weak import)")
        self.assertEqual(import_audit.label({"nid": "abc", "name": "sceFoo", "weak": False,
                                             "name_verified": False}),
                         "abc  sceFoo (name does not hash to this NID)")

    def test_directory_files_lists_matching_files_only_and_refuses_non_directories(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "b.txt").write_text("", encoding="utf-8")
            (root / "a.txt").write_text("", encoding="utf-8")
            (root / "c.bin").write_text("", encoding="utf-8")
            (root / "sub.txt").mkdir()
            self.assertEqual([path.name for path in import_audit.directory_files(root, "*.txt")], ["a.txt", "b.txt"])
            with self.assertRaisesRegex(import_audit.AuditError, "not a directory"):
                import_audit.directory_files(root / "a.txt", "*")
class ClassifyTests(unittest.TestCase):
    def test_classify_gives_guest_absent_and_stub_states(self):
        self.assertEqual(import_audit.classify('n', 'libX', set(), set(), {'g'}), 'module')
        self.assertEqual(import_audit.classify('n', '', {'p'}, set(), {'g'}), 'implemented')
        self.assertEqual(import_audit.classify('n', '', set(), set(), set()), 'absent')
        self.assertEqual(import_audit.classify('n', '', {'p'}, {('p', 'n')}, set()), 'stub')

    def test_classify_gives_partial_and_implemented_states(self):
        self.assertEqual(import_audit.classify('n', '', {'p'}, {('p', 'n')}, {('p', 'n')}), 'implemented')
        self.assertEqual(import_audit.classify('n', '', {'p'}, {('p', 'n')}, set(), partial={('p', 'n')}), 'partial')
        self.assertEqual(import_audit.classify('n', '', {'p'}, set(), set()), 'implemented')
class VariantCallTests(unittest.TestCase):
    def test_unconditional_calls_skip_calls_inside_a_conditional(self):
        self.assertEqual(import_audit.unconditional_calls('{ foo(1); if (x) { bar(); } baz(); }'), {'foo', 'baz'})

    def test_variant_calls_give_one_call_list_per_arm(self):
        body = '{\n#if X\n b();\n#else\n c();\n#endif\n}'
        self.assertEqual([sorted(calls) for calls in import_audit.variant_calls(body)], [['b'], ['c']])
class FunctionExitTests(unittest.TestCase):
    def test_function_exit_detects_an_explicit_return(self):
        self.assertTrue(import_audit.function_exit('{ foo(); return 1; }'))
        self.assertFalse(import_audit.function_exit('{ foo(); }'))
class AttachNameTests(unittest.TestCase):
    def test_attach_names_marks_whether_the_name_hashes_to_the_nid(self):
        nid = nid_names.compute_nid('sceFoo')
        records = [{'nid': nid, 'name': None, 'class': 'absent'}, {'nid': 'AAAAAAAAAAA', 'name': None, 'class': 'absent'}, {'nid': nid, 'name': None, 'class': 'stub'}]
        import_audit.attach_names(records, {nid: 'sceFoo', 'AAAAAAAAAAA': 'sceBar'})
        self.assertEqual((records[0]['name'], records[0]['name_verified']), ('sceFoo', True))
        self.assertEqual((records[1]['name'], records[1]['name_verified']), ('sceBar', False))
        self.assertIsNone(records[2]['name'])
class LocateAndNamesTests(unittest.TestCase):
    def test_locate_missing_finds_only_the_names_present_in_a_root(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'libA.prx').write_bytes(b'x')
            found = import_audit.locate_missing(['libA.prx', 'libB.prx'], [root])
            self.assertIn('libA.prx', found)
            self.assertNotIn('libB.prx', found)

    def test_load_names_refuses_a_missing_file_without_downloading(self):
        with tempfile.TemporaryDirectory() as directory:
            with self.assertRaisesRegex(import_audit.AuditError, 'names file not found'):
                import_audit.load_names(Path(directory) / 'missing.csv')

class ElfSectionsTests(unittest.TestCase):
    @staticmethod
    def section(size=0, kind=1):
        return struct.pack("<IIQQQQIIQQ", 0, kind, 0, 0, 0, size, 0, 0, 0, 0)

    @staticmethod
    def image(sections, elf_class=2, endian=1, ident_version=1, version=1, offset=64, entry_size=64, count=None):
        ident = b"\x7fELF" + bytes([elf_class, endian, ident_version]) + bytes(9)
        header = struct.pack("<16sHHIQQQIHHHHHH", ident, 3, 62, version, 0, 0, offset, 0, 64, 0, 0, entry_size,
                             len(sections) if count is None else count, 0)
        return header + b"".join(sections)

    def test_returns_every_section_header(self):
        sections = import_audit.elf_sections("m.elf", self.image([self.section(kind=0), self.section(size=7, kind=3)]))
        self.assertEqual([entry[1] for entry in sections], [0, 3])
        self.assertEqual(sections[1][5], 7)

    def test_unsupported_class_endianness_or_entry_size_is_refused(self):
        for kwargs in ({"elf_class": 1}, {"endian": 2}, {"entry_size": 40}):
            with self.subTest(kwargs=kwargs), self.assertRaisesRegex(import_audit.AuditError, "only little-endian ELF64"):
                import_audit.elf_sections("m.elf", self.image([self.section()], **kwargs))

    def test_unsupported_version_is_refused(self):
        for kwargs in ({"ident_version": 2}, {"version": 2}):
            with self.subTest(kwargs=kwargs), self.assertRaisesRegex(import_audit.AuditError, "unsupported ELF version"):
                import_audit.elf_sections("m.elf", self.image([self.section()], **kwargs))

    def test_missing_section_header_table_is_refused(self):
        with self.assertRaisesRegex(import_audit.AuditError, "without a section header table"):
            import_audit.elf_sections("m.elf", self.image([self.section()], offset=0))

    def test_extended_section_count_is_read_from_the_first_section(self):
        data = self.image([self.section(size=2), self.section()], count=0)
        self.assertEqual(len(import_audit.elf_sections("m.elf", data)), 2)

    def test_section_table_past_the_end_of_the_file_is_refused(self):
        with self.assertRaises(import_audit.AuditError):
            import_audit.elf_sections("m.elf", self.image([self.section()], count=3))

class DynamicSymbolEntriesTests(unittest.TestCase):
    @staticmethod
    def image(symbols, strings):
        table = b"\0"
        offsets = {}
        for text in strings:
            offsets[text] = len(table)
            table += text.encode() + b"\0"
        entries = b"".join(struct.pack("<IBBHQQ", offsets.get(name, 0), info, other, shndx, 0, 0)
                           for name, info, other, shndx in symbols)
        return entries + table, offsets, len(entries)

    def test_imports_exports_and_needed_libraries_are_separated(self):
        symbols = [
            ("weak_import", 0x20, 0, 0),
            ("strong_import", 0x10, 0, 0),
            ("exported_func", 0x12, 0, 1),
            ("exported_object", 0x11, 3, 1),
            ("local_symbol", 0x02, 0, 1),
            ("hidden_symbol", 0x12, 2, 1),
            ("exported_func", 0x12, 0, 1),
        ]
        strings = ["weak_import", "strong_import", "exported_func", "exported_object", "local_symbol", "hidden_symbol", "libNeeded.prx"]
        data, offsets, symbol_size = self.image(symbols, strings)
        imports, exports, needed = import_audit.dynamic_symbol_entries(
            "m.elf", data, symbol_size, len(data) - symbol_size, 0, len(symbols), [offsets["libNeeded.prx"]])
        self.assertEqual(imports, {"weak_import": True, "strong_import": False})
        self.assertEqual(exports, {"exported_func", "exported_object"})
        self.assertEqual(needed, {"libNeeded.prx"})

    def test_a_strong_reference_overrides_an_earlier_weak_one(self):
        symbols = [("name", 0x20, 0, 0), ("name", 0x10, 0, 0)]
        data, _, symbol_size = self.image(symbols, ["name"])
        imports, _, _ = import_audit.dynamic_symbol_entries("m.elf", data, symbol_size, len(data) - symbol_size, 0, 2, [])
        self.assertEqual(imports, {"name": False})

    def test_nameless_symbols_and_module_suffixes(self):
        symbols = [("", 0x10, 0, 0), ("sceFoo#libSceX", 0x10, 0, 0)]
        data, _, symbol_size = self.image(symbols, ["sceFoo#libSceX"])
        imports, exports, needed = import_audit.dynamic_symbol_entries("m.elf", data, symbol_size, len(data) - symbol_size, 0, 2, [])
        self.assertEqual((imports, exports, needed), ({"sceFoo": False}, set(), set()))

    def test_truncated_symbol_table_is_refused(self):
        with self.assertRaises(import_audit.AuditError):
            import_audit.dynamic_symbol_entries("m.elf", bytes(10), 0, 0, 0, 1, [])


class ElfHasDynamicSegmentTests(unittest.TestCase):
    @staticmethod
    def header(offset, size, count):
        values = [0] * 14
        values[5], values[9], values[10] = offset, size, count
        return values

    def test_no_program_headers_has_no_dynamic_segment(self):
        self.assertFalse(import_audit.elf_has_dynamic_segment("m.elf", b"", self.header(0, 0, 0)))

    def test_finds_pt_dynamic_among_program_headers(self):
        data = bytes(64) + struct.pack("<I", 1) + bytes(52) + struct.pack("<I", 2) + bytes(52)
        self.assertTrue(import_audit.elf_has_dynamic_segment("m.elf", data, self.header(64, 56, 2)))

    def test_other_program_header_types_are_not_dynamic(self):
        data = bytes(64) + struct.pack("<I", 1) + bytes(52)
        self.assertFalse(import_audit.elf_has_dynamic_segment("m.elf", data, self.header(64, 56, 1)))

    def test_wrong_program_header_size_or_zero_offset_is_refused(self):
        with self.assertRaisesRegex(import_audit.AuditError, "56-byte program headers"):
            import_audit.elf_has_dynamic_segment("m.elf", bytes(200), self.header(64, 32, 1))
        with self.assertRaisesRegex(import_audit.AuditError, "56-byte program headers"):
            import_audit.elf_has_dynamic_segment("m.elf", bytes(200), self.header(0, 56, 1))

    def test_truncated_program_header_table_is_refused(self):
        with self.assertRaises(import_audit.AuditError):
            import_audit.elf_has_dynamic_segment("m.elf", bytes(80), self.header(64, 56, 2))


class MachoCommandsTests(unittest.TestCase):
    @staticmethod
    def image(commands, magic=0xfeedfacf):
        body = b"".join(commands)
        return struct.pack("<IiiIIIII", magic, 0, 0, 0, len(commands), len(body), 0, 0) + body

    def test_yields_each_command_with_its_offset_and_length(self):
        first = struct.pack("<II", 0x19, 16) + bytes(8)
        second = struct.pack("<II", 0x2, 8)
        self.assertEqual(list(import_audit.macho_commands("m", self.image([first, second]))), [(0x19, 32, 16), (0x2, 48, 8)])

    def test_wrong_magic_is_refused(self):
        with self.assertRaisesRegex(import_audit.AuditError, "little-endian 64-bit Mach-O"):
            list(import_audit.macho_commands("m", self.image([], magic=0xfeedface)))

    def test_command_shorter_than_its_header_or_past_the_end_is_refused(self):
        short = struct.pack("<II", 0x19, 4) + bytes(8)
        with self.assertRaisesRegex(import_audit.AuditError, "overruns"):
            list(import_audit.macho_commands("m", self.image([short])))
        long = struct.pack("<II", 0x19, 64)
        with self.assertRaisesRegex(import_audit.AuditError, "overruns"):
            list(import_audit.macho_commands("m", self.image([long])))

    def test_missing_load_commands_are_refused(self):
        data = struct.pack("<IiiIIIII", 0xfeedfacf, 0, 0, 0, 1, 64, 0, 0)
        with self.assertRaises(import_audit.AuditError):
            list(import_audit.macho_commands("m", data))


class ModuleFilesTests(unittest.TestCase):
    def write(self, directory, name, content):
        path = Path(directory) / name
        path.write_bytes(content)
        return path

    def test_elf_files_and_guest_prx_pe_files_are_yielded(self):
        with tempfile.TemporaryDirectory() as directory:
            elf = self.write(directory, "a.bin", b"\x7fELF" + bytes(8))
            guest = self.write(directory, "b.guest.prx", b"MZ" + bytes(8))
            self.write(directory, "notes.txt", b"hello world")
            self.assertEqual(sorted(import_audit.module_files(directory)), sorted([elf, guest]))

    def test_module_extension_with_foreign_content_is_refused(self):
        for name, content in (("a.prx", b"junk" + bytes(4)), ("b.elf", b"\0\0\0\0"), ("c.sprx", b"MZ" + bytes(4))):
            with self.subTest(name=name), tempfile.TemporaryDirectory() as directory:
                self.write(directory, name, content)
                with self.assertRaisesRegex(import_audit.AuditError, "expected ELF module"):
                    list(import_audit.module_files(directory))

    def test_encrypted_module_magic_is_refused_whatever_the_name(self):
        for magic in (b"\x4f\x15\x3d\x1d", b"\x54\x14\xf5\xee"):
            with self.subTest(magic=magic), tempfile.TemporaryDirectory() as directory:
                self.write(directory, "data.bin", magic + bytes(4))
                with self.assertRaisesRegex(import_audit.AuditError, "expected ELF module"):
                    list(import_audit.module_files(directory))


class MachoImportsTests(unittest.TestCase):
    @staticmethod
    def dylib(path, kind=0xc, name_offset=24):
        text = path.encode() + b"\0"
        length = (24 + len(text) + 7) // 8 * 8
        return struct.pack("<III", kind, length, name_offset) + bytes(12) + text.ljust(length - 24, b"\0")

    @staticmethod
    def image(commands):
        body = b"".join(commands)
        return struct.pack("<IiiIIIII", 0xfeedfacf, 0, 0, 0, len(commands), len(body), 0, 0) + body

    def test_collects_dylib_basenames_and_ignores_other_commands(self):
        other = struct.pack("<II", 0x19, 8)
        data = self.image([self.dylib("/usr/lib/libfoo.dylib"), other, self.dylib("@rpath/libbar.dylib", kind=0x80000018)])
        self.assertEqual(import_audit.macho_imports("m", data), {"libfoo.dylib", "libbar.dylib"})

    def test_name_offset_outside_the_command_is_refused(self):
        for offset in (8, 4096):
            with self.assertRaisesRegex(import_audit.AuditError, "name offset"):
                import_audit.macho_imports("m", self.image([self.dylib("/lib/x.dylib", name_offset=offset)]))

    def test_image_without_dylib_commands_has_no_imports(self):
        self.assertEqual(import_audit.macho_imports("m", self.image([])), set())


class FastScanTests(unittest.TestCase):
    def test_is_qualified_matches_member_and_scope_prefixes_only(self):
        cases = [
            ("obj.call()", 4, True),
            ("ptr-> call()", 6, True),
            ("ns::call()", 4, True),
            ("Box<int> :: call()", 12, True),
            ("::call()", 2, False),
            ("return ::call()", 9, False),
            ("else ::call()", 7, False),
            ("co_await ::call()", 11, False),
            ("call()", 0, False),
        ]
        for text, pos, expected in cases:
            with self.subTest(text=text):
                self.assertEqual(import_audit._is_qualified(text, pos), expected)

    def test_iter_stub_wrappers_matches_progress_regex_on_multiline_signatures(self):
        text = (
            "if (flag) {\n    NotImplemented_nid_no_patch();\n}\n"
            "int x = 1; static int same_line() {\n    return 0;\n}\n"
            "static\n[[noreturn]] void multi_line(\n    int a,\n    int b\n) noexcept -> void {\n"
            "    NotImplemented_nid_no_patch();\n}\n"
            "int plain_helper(int v) const {\n    return v;\n}\n"
        )
        expected = [(m.group(1), m.start(), m.end()) for m in import_audit.progress.STUB_WRAPPER.finditer(text)]
        actual = [(m.group(1), m.start(), m.end()) for m in import_audit._iter_stub_wrappers(text)]
        self.assertEqual(actual, expected)
        self.assertEqual([name for name, _, _ in actual], ["multi_line", "plain_helper"])

    def test_calls_any_unconditionally_respects_blocks_exits_and_lambdas(self):
        calls = {"stub"}
        self.assertTrue(import_audit._calls_any_unconditionally("{ auto f = []() { return 1; }; stub(); }", calls))
        self.assertTrue(import_audit._calls_any_unconditionally("{ { stub(); } }", calls))
        self.assertFalse(import_audit._calls_any_unconditionally("{ return 0; stub(); }", calls))
        self.assertFalse(import_audit._calls_any_unconditionally("{ ns::stub(); }", calls))
        self.assertFalse(import_audit._calls_any_unconditionally("{ if (ok) { stub(); } }", calls))

    def test_library_scan_preserves_test_dir_rules_and_unbalanced_helper_error(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            lib = root / "libSceSample"
            (lib / "tests").mkdir(parents=True)
            (lib / "test").mkdir(parents=True)
            (lib / "src" / "Tests").mkdir(parents=True)
            (lib / ".cpp").write_text(
                'APS5_EXPORT("AAAAAAAAAAA", sceDotFile)\n' + STUB_SOURCE.format(name="sceDotFile"),
                encoding="utf-8",
            )
            (lib / "tests" / "ignored.cpp").write_text(
                'APS5_EXPORT("BBBBBBBBBBB", sceInTests)\n' + DONE_SOURCE.format(name="sceInTests"),
                encoding="utf-8",
            )
            (lib / "test" / "alias_skip.cpp").write_text(
                'APS5_EXPORT("CCCCCCCCCCC", sceInLowerTest)\n' + DONE_SOURCE.format(name="sceInLowerTest"),
                encoding="utf-8",
            )
            (lib / "src" / "Tests" / "upper_skip.cpp").write_text(
                'APS5_EXPORT("DDDDDDDDDDD", sceInUpperTests)\n' + DONE_SOURCE.format(name="sceInUpperTests"),
                encoding="utf-8",
            )
            self.assertEqual(import_audit.conditional_stubs(lib), {"sceInLowerTest", "sceInUpperTests"})
            stubs, partial = import_audit.source_stub_classes(root)
            self.assertIn(("libSceSample.prx", "AAAAAAAAAAA"), stubs)
            self.assertEqual(partial, set())

            (lib / "broken_helper.cpp").write_text(
                "static void helper() {\n#ifdef BROKEN\n    NotImplemented_nid_no_patch();\n}\n",
                encoding="utf-8",
            )
            with self.assertRaisesRegex(import_audit.AuditError, "without a matching #endif"):
                import_audit.conditional_stubs(lib)


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--shard":
        if len(sys.argv) != 3 or "/" not in sys.argv[2]:
            print("usage: test_import_audit.py --shard INDEX/COUNT", file=sys.stderr)
            raise SystemExit(2)
        try:
            shard_index, shard_count = (int(part) for part in sys.argv[2].split("/", 1))
            suite = import_audit_test_shard(shard_index, shard_count)
        except ValueError as error:
            print(f"invalid shard: {error}", file=sys.stderr)
            raise SystemExit(2)
        result = unittest.TextTestRunner().run(suite)
        raise SystemExit(0 if result.wasSuccessful() else 1)
    unittest.main()
